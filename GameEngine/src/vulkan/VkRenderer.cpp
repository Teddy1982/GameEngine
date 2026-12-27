#include <imgui_impl_glfw.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/quaternion.hpp>

#include <ctime>
#include <cstdlib>
#include <algorithm>
#include <filesystem>
#include <iterator>
#include <set>
#include <utility>

#define VMA_IMPLEMENTATION
#include <vk_mem_alloc.h>

#include "VkRenderer.h"

#include "Framebuffer.h"
#include "SelectionFramebuffer.h"
#include "CommandPool.h"
#include "CommandBuffer.h"
#include "SyncObjects.h"
#include "Renderpass.h"
#include "SecondaryRenderpass.h"
#include "SelectionRenderpass.h"

#include "PipelineLayout.h"
#include "SkinningPipeline.h"
#include "ComputePipeline.h"
#include "LinePipeline.h"
#include "GroundMeshPipeline.h"
#include "SkyboxPipeline.h"

#include "../model/InstanceSettings.h"
#include "../model/AssimpSettingsContainer.h"
#include "../tools/YamlParser.h"
#include "../tools/PrefabAssets.h"
#include "../tools/SceneObjectIds.h"
#include "../tools/Tools.h"

#include "../tools/Logger.h"
#include "../tools/AudioManager.h"
#include "../scripting/ScriptInstanceActor.h"
#include "../editor/User_interface_globals.h"

VkRenderer::VkRenderer(GLFWwindow *window) {
  mRenderData.rdWindow = window;
  mModelInstCamData.micProjectScripts = &mProjectScripts;
  mModelInstCamData.micCreatePrefab = [this](const auto& instance, std::string_view name, std::string_view reference, bool includeChildren) {
    return createPrefab(instance, name, reference, includeChildren);
  };
  const auto queuePrefab = [this](std::string_view reference, std::optional<glm::vec3> position) {
    if (mRenderData.rdApplicationMode != appMode::edit || mProjectScripts.Name().empty() ||
        (position && !scripting::IsFinite(*position))) return;
    mModelInstCamData.micEditorPrefabStatus.clear();
    mModelInstCamData.micEditorPrefabFailed = false;
    mEditorPrefabRequest = EditorPrefabRequest{std::string(reference), mProjectScripts.ProjectRevision(),
        mModelInstCamData.micSceneRevision, position};
  };
  mModelInstCamData.micQueueEditorPrefab = [queuePrefab](std::string_view reference) { queuePrefab(reference, {}); };
  mModelInstCamData.micQueueViewportPrefab = [queuePrefab](std::string_view reference, glm::vec3 position) {
    queuePrefab(reference, position);
  };
  mModelInstCamData.micQueuePrefabLinkEdit = [this](const auto& instance, auto edit) {
    if (!instance || mRenderData.rdApplicationMode != appMode::edit) return;
    const auto& link = instance->getPrefabLink();
    if (link) mEditorPrefabLinkRequest = EditorPrefabLinkRequest{instance, edit, *link,
        mProjectScripts.ProjectRevision(), mModelInstCamData.micSceneRevision};
  };
  const auto projects = mProjectScripts.Projects();
  if (projects.size() == 1) mProjectScripts.Select(projects.front());
}

void VkRenderer::attachAudio(AudioManager& audio) {
  mModelInstCamData.micAudioManager = &audio;
  audio.setSoundAssets(mModelInstCamData.micSoundAssets);
  applyAudioMix();
  audio.setSurfaceLookup([this](int face) { return audioSurfaceAt(face); });
}

bool VkRenderer::init(unsigned int width, unsigned int height) {
  /* randomize rand() and randomization for std::shuffle in navigation */
  std::srand(static_cast<int>(time(nullptr)));
  unsigned int seed = mRandomDevice();
  mRandomEngine = std::default_random_engine(seed);

  /* init app mode map first */
  mRenderData.mAppModeMap[appMode::edit] = "Edit";
  mRenderData.mAppModeMap[appMode::view] = "View";
  mRenderData.mAppModeMap[appMode::play] = "Play";

  /* save orig window title, add current mode */
  mOrigWindowTitle = mModelInstCamData.micGetWindowTitleFunction();
  setModeInWindowTitle();

  /* save orig window title, add current mode */
  mRenderData.rdWidth = width;
  mRenderData.rdHeight = height;

  if (!mRenderData.rdWindow) {
    Logger::log(1, "%s error: invalid GLFWwindow handle\n", __FUNCTION__);
    return false;
  }

  if (!deviceInit()) {
    return false;
  }

  if (!initVma()) {
    return false;
  }

  if (!getQueues()) {
    return false;
  }

  if (!createSwapchain()) {
    return false;
  }

  /* must be done AFTER swapchain as we need data from it */
  if (!createDepthBuffer()) {
    return false;
  }

  if (!createSelectionImage()) {
    return false;
  }

  if (!createCommandPools()) {
    return false;
  }

  if (!createCommandBuffers()) {
    return false;
  }

  if (!createVertexBuffers()) {
    return false;
  }

  if (!createMatrixUBO()) {
    return false;
  }

  if (!createSSBOs()) {
    return false;
  }

  if (!createDescriptorPool()) {
    return false;
  }

  if (!createDescriptorLayouts()) {
    return false;
  }

  if (!createDescriptorSets()) {
    return false;
  }

  if (!createRenderPass()) {
    return false;
  }

  if (!createPipelineLayouts()) {
    return false;
  }

  if (!createPipelines()) {
    return false;
  }

  if (!createFramebuffer()) {
    return false;
  }

  if (!createSyncObjects()) {
    return false;
  }

  if (!initUserInterface()) {
    return false;
  }

  mWorldBoundaries = std::make_shared<BoundingBox3D>(mRenderData.rdDefaultWorldStartPos, mRenderData.rdDefaultWorldSize);
  mRenderData.rdWorldStartPos = mWorldBoundaries->getFrontTopLeft();
  mRenderData.rdWorldSize = mWorldBoundaries->getSize();
  initOctree(mRenderData.rdOctreeThreshold, mRenderData.rdOctreeMaxDepth);
  Logger::log(1, "%s: octree initialized\n", __FUNCTION__);

  initTriangleOctree(mRenderData.rdLevelOctreeThreshold, mRenderData.rdLevelOctreeMaxDepth);
  Logger::log(1, "%s: triangle octree initialized\n", __FUNCTION__);

  mModelInstCamData.micOctreeGetBoxesCallbackFunction = [this]() { return mOctree->getTreeBoxes(); };
  mModelInstCamData.micWorldGetBoundariesCallbackFunction = [this]() { return getWorldBoundaries(); };

  /* register instance/model callbacks */
  mModelInstCamData.micModelCheckCallbackFunction = [this](std::string fileName) { return hasModel(fileName); };
  mModelInstCamData.micModelAddCallbackFunction = [this](std::string fileName, bool initialInstance, bool withUndo) { return addModel(fileName, initialInstance, withUndo); };
  mModelInstCamData.micModelDeleteCallbackFunction = [this](std::string modelName, bool withUndo) { deleteModel(modelName, withUndo); };

  mModelInstCamData.micInstanceAddCallbackFunction = [this](std::shared_ptr<AssimpModel> model) { return addInstance(model); };
  mModelInstCamData.micInstanceAddManyCallbackFunction = [this](std::shared_ptr<AssimpModel> model, int numInstances) { addInstances(model, numInstances); };
  mModelInstCamData.micInstanceDeleteCallbackFunction = [this](std::shared_ptr<AssimpInstance> instance, bool withUndo) { deleteInstance(instance, withUndo) ;};
  mModelInstCamData.micInstanceCloneCallbackFunction = [this](std::shared_ptr<AssimpInstance> instance) { cloneInstance(instance); };
  mModelInstCamData.micInstanceCloneManyCallbackFunction = [this](std::shared_ptr<AssimpInstance> instance, int numClones) { cloneInstances(instance, numClones); };

  mModelInstCamData.micInstanceCenterCallbackFunction = [this](std::shared_ptr<AssimpInstance> instance) { centerInstance(instance); };

  mModelInstCamData.micUndoCallbackFunction = [this]() { undoLastOperation(); };
  mModelInstCamData.micRedoCallbackFunction = [this]() { redoLastOperation(); };

  mModelInstCamData.micLoadConfigCallbackFunction = [this](std::string configFileName) { return loadConfigFile(configFileName); };
  mModelInstCamData.micSaveConfigCallbackFunction = [this](std::string configFileName) { return saveConfigFile(configFileName); };
  mModelInstCamData.micLoadSkyboxCallbackFunction = [this](const std::string& file) {
    if (!loadSkybox(file)) return false;
    mRenderData.rdDrawSkybox = true;
    setConfigDirtyFlag(mConfigIsDirty);
    return true;
  };
  mModelInstCamData.micNewConfigCallbackFunction = [this]() { createEmptyConfig(); };

  mModelInstCamData.micSetConfigDirtyCallbackFunction = [this](bool flag) { setConfigDirtyFlag(flag); };
  mModelInstCamData.micGetConfigDirtyCallbackFunction = [this]() { return getConfigDirtyFlag(); };

  mModelInstCamData.micCameraCloneCallbackFunction = [this]() { cloneCamera(); };
  mModelInstCamData.micCameraDeleteCallbackFunction = [this]() { deleteCamera(); };
  mModelInstCamData.micCameraNameCheckCallbackFunction = [this](std::string cameraName) { return checkCameraNameUsed(cameraName); };

  mModelInstCamData.micInstanceGetPositionsCallbackFunction = [this]() { return getPositionOfAllInstances(); };

  mModelInstCamData.micEditNodeGraphCallbackFunction = [this](std::string graphName) { editGraph(graphName); };
  mModelInstCamData.micCreateEmptyNodeGraphCallbackFunction= [this]() { return createEmptyGraph(); };

  mModelInstCamData.micInstanceAddBehaviorCallbackFunction = [this](std::shared_ptr<AssimpInstance> instance, std::shared_ptr<SingleInstanceBehavior> behavior) {
    addBehavior(instance, behavior);
  };
  mModelInstCamData.micInstanceDelBehaviorCallbackFunction = [this](std::shared_ptr<AssimpInstance> instance) { delBehavior(instance); };
  mModelInstCamData.micModelAddBehaviorCallbackFunction = [this](std::string modelName, std::shared_ptr<SingleInstanceBehavior> behavior) {
    addModelBehavior(modelName, behavior);
  };
  mModelInstCamData.micModelDelBehaviorCallbackFunction = [this](std::string modelName) { delModelBehavior(modelName); };
  mModelInstCamData.micNodeEventCallbackFunction = [this](std::shared_ptr<AssimpInstance> instance, nodeEvent event) { addBehaviorEvent(instance, event); };
  mModelInstCamData.micPostNodeTreeDelBehaviorCallbackFunction = [this](std::string nodeTreeName) { postDelNodeTree(nodeTreeName); };

  mModelInstCamData.micLevelCheckCallbackFunction = [this](std::string levelFileName) { return hasLevel(levelFileName); };
  mModelInstCamData.micLevelAddCallbackFunction = [this](std::string levelFileName) { return addLevel(levelFileName); };
  mModelInstCamData.micLevelDeleteCallbackFunction = [this](std::string levelName) { deleteLevel(levelName); };
  mModelInstCamData.micLevelGenerateLevelDataCallbackFunction = [this]() { generateLevelVertexData(); };

  mModelInstCamData.micIkIterationsCallbackFunction = [this](int iterations) { mIKSolver.setNumIterations(iterations); };

  mModelInstCamData.micGetNavTargetsCallbackFunction = [this]() { return getNavTargets(); };

  mRenderData.rdAppExitCallbackFunction = [this]() { doExitApplication(); };
  mModelInstCamData.micSsetAppModeCallbackFunction = [this](appMode newMode) { setAppMode(newMode); };
  Logger::log(1, "%s: callbacks initialized\n", __FUNCTION__);

  /* init camera strings */
  mModelInstCamData.micCameraProjectionMap[cameraProjection::perspective] = "Perspective";
  mModelInstCamData.micCameraProjectionMap[cameraProjection::orthogonal] = "Orthogonal";

  mModelInstCamData.micCameraTypeMap[cameraType::free] = "Free";
  mModelInstCamData.micCameraTypeMap[cameraType::firstPerson] = "First Person";
  mModelInstCamData.micCameraTypeMap[cameraType::thirdPerson] = "Third Person";
  mModelInstCamData.micCameraTypeMap[cameraType::thirdPerson_editMode] = "Third Person (Edit Mode)";
  mModelInstCamData.micCameraTypeMap[cameraType::stationary] = "Stationary (fixed)";
  mModelInstCamData.micCameraTypeMap[cameraType::stationaryFollowing] = "Stationary (following target)";

  /* init other maps */
  mModelInstCamData.micMoveStateMap[moveState::idle] = "Idle";
  mModelInstCamData.micMoveStateMap[moveState::walk] = "Walk";
  mModelInstCamData.micMoveStateMap[moveState::run] = "Run";
  mModelInstCamData.micMoveStateMap[moveState::jump] = "Jump";
  mModelInstCamData.micMoveStateMap[moveState::hop] = "Hop";
  mModelInstCamData.micMoveStateMap[moveState::pick] = "Pick";
  mModelInstCamData.micMoveStateMap[moveState::punch] = "Punch";
  mModelInstCamData.micMoveStateMap[moveState::roll] = "Roll";
  mModelInstCamData.micMoveStateMap[moveState::kick] = "Kick";
  mModelInstCamData.micMoveStateMap[moveState::interact] = "Interact";
  mModelInstCamData.micMoveStateMap[moveState::wave] = "Wave";

  mModelInstCamData.micMoveDirectionMap[moveDirection::none] = "None";
  mModelInstCamData.micMoveDirectionMap[moveDirection::forward] = "Forward";
  mModelInstCamData.micMoveDirectionMap[moveDirection::back] = "Backward";
  mModelInstCamData.micMoveDirectionMap[moveDirection::left] = "Left";
  mModelInstCamData.micMoveDirectionMap[moveDirection::right] = "Right";
  mModelInstCamData.micMoveDirectionMap[moveDirection::any] = "Any";

  mModelInstCamData.micNodeUpdateMap[nodeEvent::none] = "None";
  mModelInstCamData.micNodeUpdateMap[nodeEvent::instanceToInstanceCollision] = "Inst to Inst collision";
  mModelInstCamData.micNodeUpdateMap[nodeEvent::interaction] = "Interaction";
  mModelInstCamData.micNodeUpdateMap[nodeEvent::instanceToLevelCollision] = "Inst to Level collision";
  mModelInstCamData.micNodeUpdateMap[nodeEvent::navTargetReached] = "Nav Target Reached";

  mModelInstCamData.micFaceAnimationNameMap[faceAnimation::none] = "None";
  mModelInstCamData.micFaceAnimationNameMap[faceAnimation::angry] = "Angry";
  mModelInstCamData.micFaceAnimationNameMap[faceAnimation::worried] = "Worried";
  mModelInstCamData.micFaceAnimationNameMap[faceAnimation::surprised] = "Surprised";
  mModelInstCamData.micFaceAnimationNameMap[faceAnimation::happy] = "Happy";

  mModelInstCamData.micHeadMoveAnimationNameMap[headMoveDirection::left] = "Left";
  mModelInstCamData.micHeadMoveAnimationNameMap[headMoveDirection::right] = "Right";
  mModelInstCamData.micHeadMoveAnimationNameMap[headMoveDirection::up] = "Up";
  mModelInstCamData.micHeadMoveAnimationNameMap[headMoveDirection::down] = "Down";

  projectWindow.setModelInstanceCamData(mModelInstCamData);
  gameObjectHierarchy.setModelInstanceCamData(mModelInstCamData);
  inspectorWindow.init(mRenderData);
  inspectorWindow.setModelInstanceCamData(mModelInstCamData);
  levelHierarchy.setModelInstanceCamData(mModelInstCamData);

  /* simple color and intensity mapping to timestamps */
  mRenderData.rdTimeOfDayLightSettings[timeOfDay::midnight] =
  { 0.0f, 80.0f, 75.0f, 0.1f, glm::vec3(0.28f, 0.27f, 0.6f) };
  mRenderData.rdTimeOfDayLightSettings[timeOfDay::preMorning] =
  { 300.0f, 80.0f, 75.0f, 0.2f, glm::vec3(0.28f, 0.27f, 0.6f) };
  mRenderData.rdTimeOfDayLightSettings[timeOfDay::morning] =
  { 360.0f, 30.0f, 40.0f, 0.8f, glm::vec3(1.0f, 0.5f, 0.0f) };
  mRenderData.rdTimeOfDayLightSettings[timeOfDay::noon] =
  { 720.0f, 90.0f, 40.0f, 0.96f, glm::vec3(1.0f, 0.87f, 0.75f) };
  mRenderData.rdTimeOfDayLightSettings[timeOfDay::evening] =
  { 1080.0f, 150.0f, 40.0f, 0.75f, glm::vec3(0.93f, 0.36f, 0.43f) };
  mRenderData.rdTimeOfDayLightSettings[timeOfDay::postEvening] =
  { 1140.0f, 80.0f, 75.0f, 0.2f, glm::vec3(0.28f, 0.27f, 0.6f) };
  mRenderData.rdTimeOfDayLightSettings[timeOfDay::preMidnight] =
  { 1440.0f, 80.0f, 75.0f, 0.1f, glm::vec3(0.28f, 0.27f, 0.6f) };
  /* time is higher than wrap-around, never chosen */
  mRenderData.rdTimeOfDayLightSettings[timeOfDay::fullLight] =
  { 2880.0f, 40.0f, 90.0f, 1.0f, glm::vec3(1.0f) };

  Logger::log(1, "%s: enum to string maps initialized\n", __FUNCTION__);

  /* valid, but empty line meshes */
  mLineMesh = std::make_shared<VkLineMesh>();
  mAABBMesh = std::make_shared<VkLineMesh>();
  mLevelOctreeMesh = std::make_shared<VkLineMesh>();
  mLevelWireframeMesh = std::make_shared<VkLineMesh>();
  mIKFootPointMesh = std::make_shared<VkLineMesh>();
  mRenderData.rdLevelWireframeMiniMapMesh = std::make_shared<VkLineMesh>();
  mLevelGroundNeighborsMesh = std::make_shared<VkLineMesh>();
  mInstancePathMesh = std::make_shared<VkLineMesh>();
  Logger::log(1, "%s: line mesh storages initialized\n", __FUNCTION__);

  mSkyboxModel.init();
  VkSkyboxMesh skyboxMesh = mSkyboxModel.getVertexData();
  VertexBuffer::uploadData(mRenderData, mSkyboxBuffer, skyboxMesh);
  mSkyboxVertexCount = static_cast<uint32_t>(skyboxMesh.vertices.size());

  mBehaviorManager = std::make_shared<BehaviorManager>();
  mInstanceNodeActionCallbackFunction = [this](std::shared_ptr<AssimpInstance> instance, graphNodeType nodeType,
      instanceUpdateType updateType, nodeCallbackVariant data, bool extraSetting) {
    updateInstanceSettings(instance, nodeType, updateType, data, extraSetting);
  };
  mBehaviorManager->setNodeActionCallback(mInstanceNodeActionCallbackFunction);
  Logger::log(1, "%s: behavior data initialized\n", __FUNCTION__);

  mGraphEditor = std::make_shared<GraphEditor>();
  Logger::log(1, "%s: graph editor initialized\n", __FUNCTION__);

  /* signal graphics semaphore before doing anything else to be able to run compute submit */
  VkSubmitInfo submitInfo{};
  submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
  submitInfo.signalSemaphoreCount = 1;
  submitInfo.pSignalSemaphores = &mRenderData.rdGraphicSemaphore;

  VkResult result = vkQueueSubmit(mRenderData.rdGraphicsQueue, 1, &submitInfo, VK_NULL_HANDLE);
  if (result != VK_SUCCESS) {
    Logger::log(1, "%s error: failed to submit initial semaphore (%i)\n", __FUNCTION__, result);
    return false;
  }

  /* try to load the default configuration file */
/*
  if (loadConfigFile(mDefaultConfigFileName)) {
    Logger::log(1, "%s: loaded default config file '%s'\n", __FUNCTION__, mDefaultConfigFileName.c_str());
  } else {
    Logger::log(1, "%s: could not load default config file '%s'\n", __FUNCTION__, mDefaultConfigFileName.c_str());
    /* clear everything and add null model/instance/settings container */
    createEmptyConfig();
//  }

  mFrameTimer.start();

  Logger::log(1, "%s: Vulkan renderer initialized to %ix%i\n", __FUNCTION__, width, height);

  mApplicationRunning = true;
  return true;
}

ModelInstanceCamData& VkRenderer::getModInstCamData() {
  return mModelInstCamData;
}

bool VkRenderer::loadConfigFile(std::string configFileName) {
  if (mProjectScripts.IsCompiling()) return false;
  mPlayAfterScriptBuild = false;
  YamlParser parser;
  if (!parser.loadYamlFile(configFileName)) {
    return false;
  }

  std::string yamlFileVersion = parser.getFileVersion();
  if (yamlFileVersion.empty()) {
    Logger::log(1, "%s error: could not check file version of YAML config file '%s'\n", __FUNCTION__, parser.getFileName().c_str());
    return false;
  }

  auto ui = parser.getGameUI();
  if (!ui) {
    Logger::log(1, "Scene: invalid game-ui in '%s'\n", configFileName.c_str());
    return false;
  }
  /* we delete all models and instances at this point, the requesting dialog has been confirmed */
  removeAllModelsAndInstances();
  mModelInstCamData.micGameUI = std::move(*ui);

  const bool hasProject = parser.hasKey("project");
  if (hasProject) {
    std::string sceneProject;
    if (!parser.getValue("project", sceneProject) || !mProjectScripts.Select(sceneProject, true)) {
      mProjectScripts.Select("");
    }
  }
  mModelInstCamData.micSoundAssets = parser.getSoundAssets();
  if (auto* audio = mModelInstCamData.micAudioManager) audio->setSoundAssets(mModelInstCamData.micSoundAssets);

  /* reset octree display */
  userInterface.resetPositionWindowOctreeView();

  /* load level data */
  std::vector<LevelSettings> savedLevelSettings = parser.getLevelConfigs();
  if (savedLevelSettings.empty()) {
    Logger::log(1, "%s warning: no level in file '%s', skipping\n", __FUNCTION__, parser.getFileName().c_str());
  } else {
       
    for (auto& levelSetting : savedLevelSettings) {
      /* skip level data generation here, will be done after all levels are loaded */
      if (!addLevel(levelSetting.lsLevelFilenamePath, false)) {
        return false;
      }

      std::shared_ptr<AssimpLevel> level = getLevel(levelSetting.lsLevelFilenamePath);
      if (!level) {
        return false;
      }

      level->setLevelSettings(levelSetting);

      Level levelObject;
      levelObject.level = level;
      levelObject.fileType = FileType::LEVEL;
      levelHierarchy.addLevel(levelObject);
    }

    /* restore level settings before generating the level data  */
    mRenderData.rdEnablePhysXGravity = parser.getGravityEnabled();
    mRenderData.rdMaxLevelGroundSlopeAngle = parser.getMaxGroundSlopeAngle();
    mRenderData.rdMaxStairstepHeight = parser.getMaxStairStepHeight();

    /* regenerate vertex data */
    generateLevelVertexData();

    /* restore selected level num */
    int selectedLevel = parser.getSelectedLevelNum();
    if (selectedLevel < mModelInstCamData.micLevels.size()) {
      mModelInstCamData.micSelectedLevel = selectedLevel;
    } else {
      mModelInstCamData.micSelectedLevel = 0;
    }
  }

  /* get models */
  std::vector<ModelSettings> savedModelSettings = parser.getModelConfigs();
  if (savedModelSettings.empty() && !parser.isEmptySequence("models")) {
    Logger::log(1, "%s error: no model files in file '%s'\n", __FUNCTION__, parser.getFileName().c_str());
    return false;
  }

  for (auto& modSetting : savedModelSettings) {
    if (!addModel(modSetting.msModelFilenamePath, false, false)) {
      return false;
    }
    std::shared_ptr<AssimpModel> model = getModel(modSetting.msModelFilenamePath);
    if (!model) {
      return false;
    }

    model->setModelSettings(modSetting);
  }

  /* restore selected model number */
  int selectedModel = parser.getSelectedModelNum();
  if (selectedModel < mModelInstCamData.micModelList.size()) {
    mModelInstCamData.micSelectedModel = selectedModel;
  } else {
    mModelInstCamData.micSelectedModel = 0;
  }

  /* get node trees for behavior, needed to be set (copied) in instances */
  std::vector<ExtendedBehaviorData> behaviorData = parser.getBehaviorData();
  if (behaviorData.empty()) {
    Logger::log(1, "%s error: no behaviors in file '%s', skipping\n", __FUNCTION__, parser.getFileName().c_str());
  } else {
    for (const auto& behavior : behaviorData) {
      Logger::log(1, "%s: found behavior '%s'\n", __FUNCTION__, behavior.bdName.c_str());

      std::shared_ptr<SingleInstanceBehavior> newBehavior = std::make_shared<SingleInstanceBehavior>();
      std::shared_ptr<GraphNodeFactory> factory = std::make_shared<GraphNodeFactory>([&](int nodeId) { newBehavior->updateNodeStatus(nodeId); });

      std::shared_ptr<BehaviorData> data = newBehavior->getBehaviorData();
      for (const auto& link : behavior.bdGraphLinks) {
        Logger::log(1, "%s: found link %i from out pin %i to in pin %i\n", __FUNCTION__, link.first, link.second.first, link.second.second);
      }
      data->bdGraphLinks = behavior.bdGraphLinks;

      for (const auto& nodeData : behavior.nodeImportData) {
        data->bdGraphNodes.emplace_back(factory->makeNode(nodeData.nodeType, nodeData.nodeId));
        Logger::log(1, "%s: created new node %i with type %i\n", __FUNCTION__, nodeData.nodeId, nodeData.nodeType);

        int newNodeId = nodeData.nodeId;
        const auto iter = std::find_if(data->bdGraphNodes.begin(), data->bdGraphNodes.end(), [newNodeId](const auto& existingNode) {
          return existingNode->getNodeId() == newNodeId;
        });

        for (const auto& prop : nodeData.nodeProperties) {
          Logger::log(1, "%s: %s has prop %s\n", __FUNCTION__, prop.first.c_str(), prop.second.c_str());
        }
        if (iter != data->bdGraphNodes.end()) {
          (*iter)->importData(nodeData.nodeProperties);
        }
      }

      data->bdEditorSettings = behavior.bdEditorSettings;
      data->bdName = behavior.bdName;

      mModelInstCamData.micBehaviorData.emplace(behavior.bdName, std::move(newBehavior));
    }
  }

  /* load instances */
  std::vector<ExtendedInstanceSettings> savedInstanceSettings = parser.getInstanceConfigs();
  if (savedInstanceSettings.empty() && !parser.isEmptySequence("instances")) {
    Logger::log(1, "%s warning: no instance in file '%s'\n", __FUNCTION__, parser.getFileName().c_str());
    return false;
  }

  try {
    if (const auto changed = scene_object_ids::Repair(savedInstanceSettings); changed != 0)
      Logger::log(1, "Scene: initialized or repaired %zu object IDs; save the scene to retain them\n", changed);
  } catch (const std::exception& e) {
    Logger::log(1, "Scene: could not initialize object IDs: %s\n", e.what());
    return false;
  }
  for (const auto& instSettings : savedInstanceSettings) {
    auto newInstance = addInstance(getModel(instSettings.isModelFile), false, instSettings.isSceneObjectId);
    if (!newInstance) return false;
    auto settings = instSettings;
    for (auto& slot : settings.isScripting.components) {
      if (slot.project.empty()) {
        // The pre-project example had a global ID. It now belongs to demo.
        slot.project = slot.classId == "Example.RotateActor" && !hasProject ? "demo" : mProjectScripts.Name();
      }
    }
    newInstance->setInstanceSettings(std::move(settings));

    GameObject gameObject;
    gameObject.name = instSettings.isObjectName.empty() ? instSettings.isModelFile : instSettings.isObjectName;
    gameObject.instance = newInstance;
    gameObject.fileType = FileType::MODEL;
    gameObjectHierarchy.addGameObject(gameObject);
  }

  assignInstanceIndices();

  /* restore selected instance num */
  int selectedInstance = parser.getSelectedInstanceNum();
  mModelInstCamData.micSelectedInstance = 0;
  if (selectedInstance > 0 && static_cast<size_t>(selectedInstance) < mModelInstCamData.micAssimpInstances.size()) {
    mModelInstCamData.micSelectedInstance = selectedInstance;
    const auto& instance = mModelInstCamData.micAssimpInstances[selectedInstance];
    const auto& objects = gameObjectHierarchy.gameObjects;
    const auto selected = std::find_if(objects.begin(), objects.end(), [&](const GameObject& object) {
      return object.instance == instance;
    });
    if (selected != objects.end()) {
      gameObjectHierarchy.selectedIndex = static_cast<int>(selected - objects.begin());
    }
  }

  /* restore behavior data after IDs are restored */
  for (auto& instance : mModelInstCamData.micAssimpInstances) {
    InstanceSettings instSettings = instance->getInstanceSettings();
    if (!instSettings.isNodeTreeName.empty()) {
      addBehavior(instance, mModelInstCamData.micBehaviorData.at(instSettings.isNodeTreeName));
    }
  }

  /* make sure we have the default cam */
  loadDefaultFreeCam();

  /* load cameras */
  std::vector<CameraSettings> savedCamSettings = parser.getCameraConfigs();
  if (savedCamSettings.empty()) {
    Logger::log(1, "%s warning: no cameras in file '%s', fallback to default\n", __FUNCTION__, parser.getFileName().c_str());
  } else {
    for (const auto& setting : savedCamSettings) {
      /* camera instance zero is always available, just import settings */
      if (setting.csCamName == "FreeCam") {
        Logger::log(1, "%s: restore FreeCam\n", __FUNCTION__);
        mModelInstCamData.micCameras.at(0)->setCameraSettings(setting);
      } else {
        Logger::log(1, "%s: restore camera %s\n", __FUNCTION__, setting.csCamName.c_str());
        std::shared_ptr<Camera> newCam = std::make_shared<Camera>();
        newCam->setCameraSettings(setting);
        mModelInstCamData.micCameras.emplace_back(newCam);
      }
    }

    /* now try to set the camera targets back to the chosen instances */
    for (int i = 0; i < savedInstanceSettings.size(); ++i) {
      if (!savedInstanceSettings.at(i).eisCameraNames.empty()) {
        for (const auto& camName : savedInstanceSettings.at(i).eisCameraNames) {
          /* skip over null instance */
          int instanceId = i + 1;

          /* double check */
          if (instanceId < mModelInstCamData.micAssimpInstances.size()) {
            Logger::log(1, "%s: restore camera instance settings for instance %i (cam: %s)\n", __FUNCTION__, instanceId, camName.c_str());
            std::shared_ptr<AssimpInstance> instanceToFollow = mModelInstCamData.micAssimpInstances.at(instanceId);

            auto iter = std::find_if(mModelInstCamData.micCameras.begin(), mModelInstCamData.micCameras.end(), [camName](std::shared_ptr<Camera> cam) {
              return cam->getCameraSettings().csCamName == camName;
            });
            if (iter != mModelInstCamData.micCameras.end()) {
              (*iter)->setInstanceToFollow(instanceToFollow);
            }
          }
        }
      }
    }

    /* restore selected camera num */
    int selectedCamera = parser.getSelectedCameraNum();
    if (selectedCamera < mModelInstCamData.micCameras.size()) {
      mModelInstCamData.micSelectedCamera = selectedCamera;
    } else {
      mModelInstCamData.micSelectedCamera = 0;
    }
  }

  /* restore hightlight status, set default edit mode */
  mRenderData.rdHighlightSelectedInstance = parser.getHighlightActivated();
  mRenderData.rdInstanceEditMode = instanceEditMode::move;

  /* restore interaction and rendering settings */
  mRenderData.rdInteraction = parser.getInteractionEnabled();
  mRenderData.rdInteractionMinRange = parser.getInteractionMinRange();
  mRenderData.rdInteractionMaxRange = parser.getInteractionMaxRange();
  mRenderData.rdInteractionFOV = parser.getInteractionFOV();
  mRenderData.rdEnableFeetIK = parser.getIKEnabled();
  mRenderData.rdNumberOfIkIteratons = parser.getIKNumIterations();
  mRenderData.rdEnableNavigation = parser.getNavEnabled();
  const auto skyboxFile = parser.getSkyboxFile();
  if (!skyboxFile.empty() && !loadSkybox(skyboxFile)) {
    // Keep the configured path and visibility so a missing external asset can be restored.
    mRenderData.rdSkyboxFile = skyboxFile;
    Logger::log(1, "%s: could not restore skybox '%s'; continuing without it\n", __FUNCTION__, skyboxFile.c_str());
  }
  mRenderData.rdDrawSkybox = !skyboxFile.empty() && parser.getSkyboxEnabled();
  mModelInstCamData.micAudioMix = parser.getAudioMixSettings();
  applyAudioMix();
  mRenderData.rdFogDensity = parser.getFogDensity();
  mRenderData.rdLightSourceAngleEastWest = parser.getLightSourceAngleEastWest();
  mRenderData.rdLightSourceAngleNorthSouth = parser.getLightSourceAngleNorthSouth();
  mRenderData.rdLightSourceIntensity = parser.getLightSouceIntensity();
  mRenderData.rdLightSourceColor = parser.getLightSourceColor();
  mRenderData.rdPointLights = parser.getPointLights();
  mRenderData.rdEnableTimeOfDay = parser.getTimeOfDayEnabled();
  mRenderData.rdTimeScaleFactor = parser.getTimeOfDayScaleFactor();
  mRenderData.rdTimeOfDayPreset = parser.getTimeOfDayPreset();

  rememberSceneSettings();
  setConfigDirtyFlag(false);
  return true;
}

bool VkRenderer::saveConfigFile(std::string configFileName) {
  if (mRenderData.rdApplicationMode == appMode::play) return false;
  finishEditorPoseEdit();
  YamlParser parser;
  if (!parser.createConfigFile(mRenderData, mModelInstCamData)) {
    Logger::log(1, "%s error: could not create YAML config file!\n", __FUNCTION__);
    return false;
  }

  if (!parser.writeYamlFile(configFileName)) return false;
  rememberSceneSettings();
  setConfigDirtyFlag(false);
  return true;
}

bool VkRenderer::loadSkybox(const std::string& file) {
  VkTextureData replacement{};
  if (!Texture::loadCubemapTexture(mRenderData, replacement, file, false)) {
    Texture::cleanup(mRenderData, replacement);
    return false;
  }

  clearSkybox();
  mSkyboxTexture = replacement;
  mRenderData.rdSkyboxFile = file;
  return true;
}

void VkRenderer::clearSkybox() {
  // The current frame may already reference this texture. Free it after the render fence.
  if (mSkyboxTexture.image) {
    mRetiredSkyboxes.push_back(mSkyboxTexture);
    mSkyboxTexture = {};
  }
  mRenderData.rdSkyboxFile.clear();
  mRenderData.rdDrawSkybox = false;
}

void VkRenderer::applyAudioMix() {
  if (auto* audio = mModelInstCamData.micAudioManager) {
    const auto& mix = mModelInstCamData.micAudioMix;
    audio->setMusicVolume(mix.musicVolume);
    audio->setSoundVolume(mix.soundVolume);
    audio->setDialogVolume(mix.dialogVolume);
  }
}

void VkRenderer::rememberSceneSettings() {
  mSavedPointLights = mRenderData.rdPointLights;
  mSavedAudioMix = mModelInstCamData.micAudioMix;
  mSavedSkyboxFile = mRenderData.rdSkyboxFile;
  mSavedDrawSkybox = mRenderData.rdDrawSkybox;
}

void VkRenderer::createEmptyConfig() {
  if (mProjectScripts.IsCompiling()) return;
  mPlayAfterScriptBuild = false;
  removeAllModelsAndInstances();
  userInterface.resetPositionWindowOctreeView();
  loadDefaultFreeCam();
}

bool VkRenderer::launchGame(std::string config) {
  if (!loadConfigFile(std::move(config))) return false;
  mStandaloneGame = true;
  setAppMode(appMode::play);
  return mRenderData.rdApplicationMode == appMode::play || mPlayAfterScriptBuild;
}

void VkRenderer::requestExitApplication() {
  if (mStandaloneGame) { doExitApplication(); return; }
  // Play has no menu or confirmation dialogs.
  if (mRenderData.rdApplicationMode == appMode::play) {
    setAppMode(appMode::edit);
  }
  mRenderData.rdRequestApplicationExit = true;
}

void VkRenderer::doExitApplication() {
  mApplicationRunning = false;
}

void VkRenderer::finishEditorPoseEdit() {
  mMouseMove = false;
  if (mModelInstCamData.micSettingsContainer && mModelInstCamData.micSettingsContainer->finishPoseEdit())
    setConfigDirtyFlag(true);
}

void VkRenderer::undoLastOperation() {
  finishEditorPoseEdit();
  if (mModelInstCamData.micSettingsContainer->getUndoSize() == 0) {
    return;
  }

  mModelInstCamData.micSettingsContainer->undo();
  /* we need to update the index numbers in case instances were deleted,
   * and the settings files still contain the old index number */
  assignInstanceIndices();

  int selectedInstance = mModelInstCamData.micSettingsContainer->getCurrentInstance();
  if (selectedInstance < mModelInstCamData.micAssimpInstances.size()) {
    mModelInstCamData.micSelectedInstance = mModelInstCamData.micSettingsContainer->getCurrentInstance();
  } else {
    mModelInstCamData.micSelectedInstance = 0;
  }

  gameObjectHierarchy.restoreModelObjects();

  /* if we made all changes undone, the config is no longer dirty */
  if (mModelInstCamData.micSettingsContainer->getUndoSize() == 0) {
    setConfigDirtyFlag(false);
  }
}

void VkRenderer::redoLastOperation() {
  finishEditorPoseEdit();
  if (mModelInstCamData.micSettingsContainer->getRedoSize() == 0) {
    return;
  }

  mModelInstCamData.micSettingsContainer->redo();
  assignInstanceIndices();

  int selectedInstance = mModelInstCamData.micSettingsContainer->getCurrentInstance();
  if (selectedInstance < mModelInstCamData.micAssimpInstances.size()) {
    mModelInstCamData.micSelectedInstance = mModelInstCamData.micSettingsContainer->getCurrentInstance();
  } else {
    mModelInstCamData.micSelectedInstance = 0;
  }

  gameObjectHierarchy.restoreModelObjects();

  /* if any changes have been re-done, the config is dirty */
  if (mModelInstCamData.micSettingsContainer->getUndoSize() > 0) {
    setConfigDirtyFlag(true);
  }
}

void VkRenderer::addNullModelAndInstance() {
  /* create an empty null model and an instance from it */
  std::shared_ptr<AssimpModel> nullModel = std::make_shared<AssimpModel>();
  mModelInstCamData.micModelList.emplace_back(nullModel);

  std::shared_ptr<AssimpInstance> nullInstance = std::make_shared<AssimpInstance>(nullModel);
  mModelInstCamData.micAssimpInstancesPerModel[nullModel->getModelFileName()].emplace_back(nullInstance);
  mModelInstCamData.micAssimpInstances.emplace_back(nullInstance);
  assignInstanceIndices();

  /* init the central settings container */
  mModelInstCamData.micSettingsContainer.reset();
  mModelInstCamData.micSettingsContainer = std::make_shared<AssimpSettingsContainer>(nullInstance);
}

void VkRenderer::createSettingsContainerCallbacks() {
  mModelInstCamData.micSettingsContainer->getSelectedModelCallbackFunction = [this]() {return mModelInstCamData.micSelectedModel; };
  mModelInstCamData.micSettingsContainer->setSelectedModelCallbackFunction = [this](int modelId) { mModelInstCamData.micSelectedModel = modelId; };

  mModelInstCamData.micSettingsContainer->modelDeleteCallbackFunction = [this](std::string modelFileName, bool withUndo) { deleteModel(modelFileName, withUndo); };
  mModelInstCamData.micSettingsContainer->modelAddCallbackFunction = [this](std::string modelFileName, bool initialInstance, bool withUndo) { return addModel(modelFileName, initialInstance, withUndo); };
  mModelInstCamData.micSettingsContainer->modelAddExistingCallbackFunction = [this](std::shared_ptr<AssimpModel> model, int indexPos) { addExistingModel(model, indexPos); };


  mModelInstCamData.micSettingsContainer->getSelectedInstanceCallbackFunction = [this]() { return mModelInstCamData.micSelectedInstance; };
  mModelInstCamData.micSettingsContainer->setSelectedInstanceCallbackFunction = [this](int instanceId) { mModelInstCamData.micSelectedInstance = instanceId; };

  mModelInstCamData.micSettingsContainer->getInstanceEditModeCallbackFunction = [this]() { return mRenderData.rdInstanceEditMode; };
  mModelInstCamData.micSettingsContainer->setInstanceEditModeCallbackFunction = [this](instanceEditMode mode) { mRenderData.rdInstanceEditMode = mode; };

  mModelInstCamData.micSettingsContainer->instanceGetModelCallbackFunction = [this](std::string fileName) { return getModel(fileName); };
  mModelInstCamData.micSettingsContainer->instanceAddCallbackFunction = [this](std::shared_ptr<AssimpModel> model) { return addInstance(model); };
  mModelInstCamData.micSettingsContainer->instanceAddExistingCallbackFunction = [this](std::shared_ptr<AssimpInstance> instance, int indexPos, int indexPerModelPos)
    { addExistingInstance(instance, indexPos, indexPerModelPos); };
  mModelInstCamData.micSettingsContainer->instanceDeleteCallbackFunction = [this](std::shared_ptr<AssimpInstance> instance, bool withUndo) { deleteInstance(instance, withUndo) ;};
}

void VkRenderer::clearUndoRedoStacks() {
  mModelInstCamData.micSettingsContainer->removeStacks();
}

void VkRenderer::removeAllModelsAndInstances() {
  finishEditorPoseEdit();
  if (mRenderData.rdApplicationMode == appMode::play) setAppMode(appMode::edit);
  ++mModelInstCamData.micSceneRevision;
  mModelInstCamData.micGameUI.clear();
  mModelInstCamData.micSelectedGameUI.clear();
  gameObjectHierarchy.resetGameObjectHierarchy();
  levelHierarchy.resetLevelHierarchy();
  mRenderData.rdPointLights.clear();
  clearSkybox();
  mModelInstCamData.micAudioMix = {};
  applyAudioMix();
  mModelInstCamData.micSoundAssets.clear();
  mAudioFaceMaterials.clear();
  if (auto* audio = mModelInstCamData.micAudioManager) {
    audio->clearScene();
    audio->stopMusic();
    audio->setSoundAssets({});
  }
  mPhysX.clear();
  mPhysX.setLevelGeometry({}, {});
  mModelInstCamData.micSelectedInstance = 0;
  mModelInstCamData.micSelectedModel = 0;
  mModelInstCamData.micSelectedLevel = 0;

  mModelInstCamData.micAssimpInstances.erase(mModelInstCamData.micAssimpInstances.begin(),
    mModelInstCamData.micAssimpInstances.end());
  mModelInstCamData.micAssimpInstancesPerModel.clear();

  /* add models to pending delete list */
  for (const auto& model : mModelInstCamData.micModelList) {
    if (model && (model->getTriangleCount() > 0)) {
      mModelInstCamData.micPendingDeleteAssimpModels.insert(model);
    }
  }

  mModelInstCamData.micModelList.erase(mModelInstCamData.micModelList.begin(), mModelInstCamData.micModelList.end());

  /* reset all level related setings */
  resetLevelData();

  /* reset behavior data and graphEditor */
  mBehaviorManager->clear();
  mModelInstCamData.micBehaviorData.clear();
  mGraphEditor = std::make_shared<GraphEditor>();

  rememberSceneSettings();
  setConfigDirtyFlag(false);

  /* re-add null model and instance */
  addNullModelAndInstance();

  /* add callbacks */
  createSettingsContainerCallbacks();

  /* kill undo and redo stacks too */
  clearUndoRedoStacks();

  /* reset PhysX contact statistics */
  resetCollisionData();

  updateTriangleCount();
  updateLevelTriangleCount();
}

void VkRenderer::resetCollisionData() {
  mModelInstCamData.micInstanceCollisions.clear();
  mRenderData.rdNumberOfCollisions = 0;
  mRenderData.rdNumberOfTriggerOverlaps = 0;
}

void VkRenderer::loadDefaultFreeCam() {
  mModelInstCamData.micCameras.clear();

  std::shared_ptr<Camera> freeCam = std::make_shared<Camera>();
  CameraSettings freeCamSettings{};
  freeCamSettings.csCamName = "FreeCam";
  freeCamSettings.csWorldPosition = glm::vec3(5.0f);
  freeCamSettings.csViewAzimuth = 310.0f;
  freeCamSettings.csViewElevation = -15.0f;

  freeCam->setCameraSettings(freeCamSettings);
  mModelInstCamData.micCameras.emplace_back(freeCam);

  mModelInstCamData.micSelectedCamera = 0;
}

bool VkRenderer::deviceInit() {
  /* instance and window - we need at least Vukan 1.1 for the "VK_KHR_maintenance1" extension */
  vkb::InstanceBuilder instBuild;
  auto instRet = instBuild
    .use_default_debug_messenger()
    .request_validation_layers()
    .require_api_version(1, 1, 0)
    .build();

  if (!instRet) {
    Logger::log(1, "%s error: could not build vkb instance\n", __FUNCTION__);
    return false;
  }
  mRenderData.rdVkbInstance = instRet.value();

  VkResult result = glfwCreateWindowSurface(mRenderData.rdVkbInstance, mRenderData.rdWindow, nullptr, &mSurface);
  if (result != VK_SUCCESS) {
    Logger::log(1, "%s error: Could not create Vulkan surface (error: %i)\n", __FUNCTION__);
    return false;
  }

  /* force anisotropy */
  /* Erforderliche GerÃƒÂ¯Ã‚Â¿Ã‚Â½tefeatures */
  VkPhysicalDeviceFeatures requiredFeatures{};
  requiredFeatures.samplerAnisotropy = VK_TRUE;
  requiredFeatures.geometryShader = VK_TRUE;
  requiredFeatures.wideLines = VK_TRUE;

  vkb::PhysicalDeviceSelector physicalDevSel{ mRenderData.rdVkbInstance };
  auto physicalDeviceRet = physicalDevSel
      .set_surface(mSurface)
      .set_required_features(requiredFeatures)
      .select();

  if (!physicalDeviceRet) {
      Logger::log(
          1,
          "%s error: could not find a physical device with samplerAnisotropy and geometryShader support\n",
          __FUNCTION__);
      return false;
  }

  mRenderData.rdVkbPhysicalDevice = physicalDeviceRet.value();

  Logger::log(
      1,
      "%s: found physical device '%s'\n",
      __FUNCTION__,
      mRenderData.rdVkbPhysicalDevice.name.c_str());

  /* required for dynamic buffer with world position matrices */
  VkDeviceSize minSSBOOffsetAlignment = mRenderData.rdVkbPhysicalDevice.properties.limits.minStorageBufferOffsetAlignment;
  Logger::log(1, "%s: the physical device has a minimal SSBO offset of %i bytes\n", __FUNCTION__, minSSBOOffsetAlignment);
  mMinSSBOOffsetAlignment = std::max(minSSBOOffsetAlignment, sizeof(glm::mat4));
  Logger::log(1, "%s: SSBO offset has been adjusted to %i bytes\n", __FUNCTION__, mMinSSBOOffsetAlignment);

  VkPhysicalDeviceFeatures availableFeatures{};
  vkGetPhysicalDeviceFeatures(mRenderData.rdVkbPhysicalDevice.physical_device, &availableFeatures);
  mRenderData.rdSsaoSupported = availableFeatures.shaderStorageImageExtendedFormats && availableFeatures.shaderImageGatherExtended;
  if (mRenderData.rdSsaoSupported) {
    mRenderData.rdVkbPhysicalDevice.features.shaderStorageImageExtendedFormats = VK_TRUE;
    mRenderData.rdVkbPhysicalDevice.features.shaderImageGatherExtended = VK_TRUE;
  }
  vkb::DeviceBuilder devBuilder{mRenderData.rdVkbPhysicalDevice};
  auto devBuilderRet = devBuilder.build();
  if (!devBuilderRet) {
    Logger::log(1, "%s error: could not get devices\n", __FUNCTION__);
    return false;
  }
  mRenderData.rdVkbDevice = devBuilderRet.value();

  return true;
}

bool VkRenderer::getQueues() {
  auto graphQueueRet = mRenderData.rdVkbDevice.get_queue(vkb::QueueType::graphics);
  if (!graphQueueRet.has_value()) {
    Logger::log(1, "%s error: could not get graphics queue\n", __FUNCTION__);
    return false;
  }
  mRenderData.rdGraphicsQueue = graphQueueRet.value();
  const auto graphicsFamily = mRenderData.rdVkbDevice.get_queue_index(vkb::QueueType::graphics);
  if (!graphicsFamily || !(mRenderData.rdVkbDevice.queue_families.at(graphicsFamily.value()).queueFlags & VK_QUEUE_COMPUTE_BIT)) {
    mRenderData.rdSsaoSupported = false;
  }

  auto presentQueueRet = mRenderData.rdVkbDevice.get_queue(vkb::QueueType::present);
  if (!presentQueueRet.has_value()) {
    Logger::log(1, "%s error: could not get present queue\n", __FUNCTION__);
    return false;
  }
  mRenderData.rdPresentQueue = presentQueueRet.value();

  auto computeQueueRet = mRenderData.rdVkbDevice.get_queue(vkb::QueueType::compute);
  if (!computeQueueRet.has_value()) {
    Logger::log(1, "%s: using shared graphics/compute queue\n", __FUNCTION__);
    mRenderData.rdComputeQueue = mRenderData.rdGraphicsQueue;
    mHasDedicatedComputeQueue = false;
  } else {
    Logger::log(1, "%s: using separate compute queue\n", __FUNCTION__);
    mRenderData.rdComputeQueue = computeQueueRet.value();
    mHasDedicatedComputeQueue = true;
  }

  return true;
}

bool VkRenderer::createDescriptorPool() {
  std::vector<VkDescriptorPoolSize> poolSizes =
  {
    { VK_DESCRIPTOR_TYPE_SAMPLER, 10000 },
    { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 10000 },
    { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 10000 },
    { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1000 },
    { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1000 },
    { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 1000 },
  };

  VkDescriptorPoolCreateInfo poolInfo{};
  poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
  poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
  poolInfo.maxSets = 10000;
  poolInfo.poolSizeCount = static_cast<uint32_t>(poolSizes.size());
  poolInfo.pPoolSizes = poolSizes.data();

  VkResult result = vkCreateDescriptorPool(mRenderData.rdVkbDevice.device, &poolInfo, nullptr, &mRenderData.rdDescriptorPool);
  if (result != VK_SUCCESS) {
    Logger::log(1, "%s error: could not init descriptor pool (error: %i)\n", __FUNCTION__, result);
    return false;
  }

  return true;
}

bool VkRenderer::createDescriptorLayouts() {
  VkResult result;

  {
    /* texture */
    VkDescriptorSetLayoutBinding assimpTextureBind{};
    assimpTextureBind.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    assimpTextureBind.binding = 0;
    assimpTextureBind.descriptorCount = 1;
    assimpTextureBind.pImmutableSamplers = nullptr;
    assimpTextureBind.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    std::vector<VkDescriptorSetLayoutBinding> assimpTexBindings = { assimpTextureBind };

    VkDescriptorSetLayoutCreateInfo assimpTextureCreateInfo{};
    assimpTextureCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    assimpTextureCreateInfo.bindingCount = static_cast<uint32_t>(assimpTexBindings.size());
    assimpTextureCreateInfo.pBindings = assimpTexBindings.data();

    result = vkCreateDescriptorSetLayout(mRenderData.rdVkbDevice.device, &assimpTextureCreateInfo,
      nullptr, &mRenderData.rdAssimpTextureDescriptorLayout);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not create Assimp texture descriptor set layout (error: %i)\n", __FUNCTION__, result);
      return false;
    }
  }

  {
    /* non-animated shader */
    VkDescriptorSetLayoutBinding assimpUboBind{};
    assimpUboBind.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    assimpUboBind.binding = 0;
    assimpUboBind.descriptorCount = 1;
    assimpUboBind.pImmutableSamplers = nullptr;
    assimpUboBind.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutBinding assimpSsboBind{};
    assimpSsboBind.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    assimpSsboBind.binding = 1;
    assimpSsboBind.descriptorCount = 1;
    assimpSsboBind.pImmutableSamplers = nullptr;
    assimpSsboBind.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    VkDescriptorSetLayoutBinding assimpSsboBind2{};
    assimpSsboBind2.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    assimpSsboBind2.binding = 2;
    assimpSsboBind2.descriptorCount = 1;
    assimpSsboBind2.pImmutableSamplers = nullptr;
    assimpSsboBind2.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    std::vector<VkDescriptorSetLayoutBinding> assimpBindings = { assimpUboBind, assimpSsboBind, assimpSsboBind2 };

    VkDescriptorSetLayoutCreateInfo assimpCreateInfo{};
    assimpCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    assimpCreateInfo.bindingCount = static_cast<uint32_t>(assimpBindings.size());
    assimpCreateInfo.pBindings = assimpBindings.data();

    result = vkCreateDescriptorSetLayout(mRenderData.rdVkbDevice.device, &assimpCreateInfo,
      nullptr, &mRenderData.rdAssimpDescriptorLayout);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not create Assimp buffer descriptor set layout (error: %i)\n", __FUNCTION__, result);
      return false;
    }
  }

  {
    /* animated shader */
    VkDescriptorSetLayoutBinding assimpUboBind{};
    assimpUboBind.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    assimpUboBind.binding = 0;
    assimpUboBind.descriptorCount = 1;
    assimpUboBind.pImmutableSamplers = nullptr;
    assimpUboBind.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutBinding assimpSkinningSsboBind{};
    assimpSkinningSsboBind.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    assimpSkinningSsboBind.binding = 1;
    assimpSkinningSsboBind.descriptorCount = 1;
    assimpSkinningSsboBind.pImmutableSamplers = nullptr;
    assimpSkinningSsboBind.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    VkDescriptorSetLayoutBinding assimpSkinningSsboBind2{};
    assimpSkinningSsboBind2.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    assimpSkinningSsboBind2.binding = 2;
    assimpSkinningSsboBind2.descriptorCount = 1;
    assimpSkinningSsboBind2.pImmutableSamplers = nullptr;
    assimpSkinningSsboBind2.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    VkDescriptorSetLayoutBinding assimpSkinningSsboBind3{};
    assimpSkinningSsboBind3.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    assimpSkinningSsboBind3.binding = 3;
    assimpSkinningSsboBind3.descriptorCount = 1;
    assimpSkinningSsboBind3.pImmutableSamplers = nullptr;
    assimpSkinningSsboBind3.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    std::vector<VkDescriptorSetLayoutBinding> assimpSkinningBindings =
      { assimpUboBind, assimpSkinningSsboBind, assimpSkinningSsboBind2, assimpSkinningSsboBind3 };

    VkDescriptorSetLayoutCreateInfo assimpSkinningCreateInfo{};
    assimpSkinningCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    assimpSkinningCreateInfo.bindingCount = static_cast<uint32_t>(assimpSkinningBindings.size());
    assimpSkinningCreateInfo.pBindings = assimpSkinningBindings.data();

    result = vkCreateDescriptorSetLayout(mRenderData.rdVkbDevice.device, &assimpSkinningCreateInfo,
      nullptr, &mRenderData.rdAssimpSkinningDescriptorLayout);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not create Assimp skinning buffer descriptor set layout (error: %i)\n", __FUNCTION__, result);
      return false;
    }
  }

  {
    /* non-animated selection shader */
    VkDescriptorSetLayoutBinding assimpSelUboBind{};
    assimpSelUboBind.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    assimpSelUboBind.binding = 0;
    assimpSelUboBind.descriptorCount = 1;
    assimpSelUboBind.pImmutableSamplers = nullptr;
    assimpSelUboBind.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutBinding assimpSelSsboBind{};
    assimpSelSsboBind.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    assimpSelSsboBind.binding = 1;
    assimpSelSsboBind.descriptorCount = 1;
    assimpSelSsboBind.pImmutableSamplers = nullptr;
    assimpSelSsboBind.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    VkDescriptorSetLayoutBinding assimpSelSsboBind2{};
    assimpSelSsboBind2.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    assimpSelSsboBind2.binding = 2;
    assimpSelSsboBind2.descriptorCount = 1;
    assimpSelSsboBind2.pImmutableSamplers = nullptr;
    assimpSelSsboBind2.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    std::vector<VkDescriptorSetLayoutBinding> assimpBindings = { assimpSelUboBind, assimpSelSsboBind, assimpSelSsboBind2 };

    VkDescriptorSetLayoutCreateInfo assimpSelCreateInfo{};
    assimpSelCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    assimpSelCreateInfo.bindingCount = static_cast<uint32_t>(assimpBindings.size());
    assimpSelCreateInfo.pBindings = assimpBindings.data();

    result = vkCreateDescriptorSetLayout(mRenderData.rdVkbDevice.device, &assimpSelCreateInfo,
      nullptr, &mRenderData.rdAssimpSelectionDescriptorLayout);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not create Assimp selection buffer descriptor set layout (error: %i)\n", __FUNCTION__, result);
      return false;
    }
  }

  {
    /* animated selection shader */
    VkDescriptorSetLayoutBinding assimpSelUboBind{};
    assimpSelUboBind.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    assimpSelUboBind.binding = 0;
    assimpSelUboBind.descriptorCount = 1;
    assimpSelUboBind.pImmutableSamplers = nullptr;
    assimpSelUboBind.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutBinding assimpSkinningSelSsboBind{};
    assimpSkinningSelSsboBind.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    assimpSkinningSelSsboBind.binding = 1;
    assimpSkinningSelSsboBind.descriptorCount = 1;
    assimpSkinningSelSsboBind.pImmutableSamplers = nullptr;
    assimpSkinningSelSsboBind.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    VkDescriptorSetLayoutBinding assimpSkinningSelSsboBind2{};
    assimpSkinningSelSsboBind2.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    assimpSkinningSelSsboBind2.binding = 2;
    assimpSkinningSelSsboBind2.descriptorCount = 1;
    assimpSkinningSelSsboBind2.pImmutableSamplers = nullptr;
    assimpSkinningSelSsboBind2.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    VkDescriptorSetLayoutBinding assimpSkinningSelSsboBind3{};
    assimpSkinningSelSsboBind3.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    assimpSkinningSelSsboBind3.binding = 3;
    assimpSkinningSelSsboBind3.descriptorCount = 1;
    assimpSkinningSelSsboBind3.pImmutableSamplers = nullptr;
    assimpSkinningSelSsboBind3.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    std::vector<VkDescriptorSetLayoutBinding> assimpSkinningBindings =
      { assimpSelUboBind, assimpSkinningSelSsboBind, assimpSkinningSelSsboBind2, assimpSkinningSelSsboBind3 };

    VkDescriptorSetLayoutCreateInfo assimpSkinningCreateInfo{};
    assimpSkinningCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    assimpSkinningCreateInfo.bindingCount = static_cast<uint32_t>(assimpSkinningBindings.size());
    assimpSkinningCreateInfo.pBindings = assimpSkinningBindings.data();

    result = vkCreateDescriptorSetLayout(mRenderData.rdVkbDevice.device, &assimpSkinningCreateInfo,
      nullptr, &mRenderData.rdAssimpSkinningSelectionDescriptorLayout);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not create Assimp skinning selection buffer descriptor set layout (error: %i)\n", __FUNCTION__, result);
      return false;
    }
  }

  {
    /* animated shader with morphs */
    VkDescriptorSetLayoutBinding assimpUboBind{};
    assimpUboBind.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    assimpUboBind.binding = 0;
    assimpUboBind.descriptorCount = 1;
    assimpUboBind.pImmutableSamplers = nullptr;
    assimpUboBind.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutBinding assimpSkinningSsboBind{};
    assimpSkinningSsboBind.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    assimpSkinningSsboBind.binding = 1;
    assimpSkinningSsboBind.descriptorCount = 1;
    assimpSkinningSsboBind.pImmutableSamplers = nullptr;
    assimpSkinningSsboBind.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    VkDescriptorSetLayoutBinding assimpSkinningSsboBind2{};
    assimpSkinningSsboBind2.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    assimpSkinningSsboBind2.binding = 2;
    assimpSkinningSsboBind2.descriptorCount = 1;
    assimpSkinningSsboBind2.pImmutableSamplers = nullptr;
    assimpSkinningSsboBind2.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    VkDescriptorSetLayoutBinding assimpSkinningSsboBind3{};
    assimpSkinningSsboBind3.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    assimpSkinningSsboBind3.binding = 3;
    assimpSkinningSsboBind3.descriptorCount = 1;
    assimpSkinningSsboBind3.pImmutableSamplers = nullptr;
    assimpSkinningSsboBind3.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    VkDescriptorSetLayoutBinding assimpSkinningSsboBind4{};
    assimpSkinningSsboBind4.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    assimpSkinningSsboBind4.binding = 4;
    assimpSkinningSsboBind4.descriptorCount = 1;
    assimpSkinningSsboBind4.pImmutableSamplers = nullptr;
    assimpSkinningSsboBind4.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    std::vector<VkDescriptorSetLayoutBinding> assimpSkinningBindings =
      { assimpUboBind, assimpSkinningSsboBind,
        assimpSkinningSsboBind2, assimpSkinningSsboBind3, assimpSkinningSsboBind4 };

    VkDescriptorSetLayoutCreateInfo assimpMorphSkinningCreateInfo{};
    assimpMorphSkinningCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    assimpMorphSkinningCreateInfo.bindingCount = static_cast<uint32_t>(assimpSkinningBindings.size());
    assimpMorphSkinningCreateInfo.pBindings = assimpSkinningBindings.data();

    result = vkCreateDescriptorSetLayout(mRenderData.rdVkbDevice.device, &assimpMorphSkinningCreateInfo,
      nullptr, &mRenderData.rdAssimpSkinningMorphDescriptorLayout);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not create Assimp morph skinning buffer descriptor set layout (error: %i)\n", __FUNCTION__, result);
      return false;
    }
  }

  {
    /* animated plus morphs selection shader */
    VkDescriptorSetLayoutBinding assimpSelUboBind{};
    assimpSelUboBind.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    assimpSelUboBind.binding = 0;
    assimpSelUboBind.descriptorCount = 1;
    assimpSelUboBind.pImmutableSamplers = nullptr;
    assimpSelUboBind.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutBinding assimpSkinningSelSsboBind{};
    assimpSkinningSelSsboBind.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    assimpSkinningSelSsboBind.binding = 1;
    assimpSkinningSelSsboBind.descriptorCount = 1;
    assimpSkinningSelSsboBind.pImmutableSamplers = nullptr;
    assimpSkinningSelSsboBind.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    VkDescriptorSetLayoutBinding assimpSkinningSelSsboBind2{};
    assimpSkinningSelSsboBind2.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    assimpSkinningSelSsboBind2.binding = 2;
    assimpSkinningSelSsboBind2.descriptorCount = 1;
    assimpSkinningSelSsboBind2.pImmutableSamplers = nullptr;
    assimpSkinningSelSsboBind2.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    VkDescriptorSetLayoutBinding assimpSkinningSelSsboBind3{};
    assimpSkinningSelSsboBind3.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    assimpSkinningSelSsboBind3.binding = 3;
    assimpSkinningSelSsboBind3.descriptorCount = 1;
    assimpSkinningSelSsboBind3.pImmutableSamplers = nullptr;
    assimpSkinningSelSsboBind3.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    VkDescriptorSetLayoutBinding assimpSkinningSelSsboBind4{};
    assimpSkinningSelSsboBind4.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    assimpSkinningSelSsboBind4.binding = 4;
    assimpSkinningSelSsboBind4.descriptorCount = 1;
    assimpSkinningSelSsboBind4.pImmutableSamplers = nullptr;
    assimpSkinningSelSsboBind4.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    std::vector<VkDescriptorSetLayoutBinding> assimpSkinningBindings =
    { assimpSelUboBind, assimpSkinningSelSsboBind,
      assimpSkinningSelSsboBind2, assimpSkinningSelSsboBind3, assimpSkinningSelSsboBind4 };

    VkDescriptorSetLayoutCreateInfo assimpMorphSkinningSelectionCreateInfo{};
    assimpMorphSkinningSelectionCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    assimpMorphSkinningSelectionCreateInfo.bindingCount = static_cast<uint32_t>(assimpSkinningBindings.size());
    assimpMorphSkinningSelectionCreateInfo.pBindings = assimpSkinningBindings.data();

    result = vkCreateDescriptorSetLayout(mRenderData.rdVkbDevice.device, &assimpMorphSkinningSelectionCreateInfo,
      nullptr, &mRenderData.rdAssimpSkinningMorphSelectionDescriptorLayout);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not create Assimp morph skinning selection buffer descriptor set layout (error: %i)\n", __FUNCTION__, result);
      return false;
    }
  }

  {
    /* animated plus morphs, per-model */
    VkDescriptorSetLayoutBinding assimpMorphPerModelSsboBind{};
    assimpMorphPerModelSsboBind.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    assimpMorphPerModelSsboBind.binding = 0;
    assimpMorphPerModelSsboBind.descriptorCount = 1;
    assimpMorphPerModelSsboBind.pImmutableSamplers = nullptr;
    assimpMorphPerModelSsboBind.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    VkDescriptorSetLayoutCreateInfo assimpMorphPerModelCreateInfo{};
    assimpMorphPerModelCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    assimpMorphPerModelCreateInfo.bindingCount = 1;
    assimpMorphPerModelCreateInfo.pBindings = &assimpMorphPerModelSsboBind;

    result = vkCreateDescriptorSetLayout(mRenderData.rdVkbDevice.device, &assimpMorphPerModelCreateInfo,
      nullptr, &mRenderData.rdAssimpSkinningMorphPerModelDescriptorLayout);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not create Assimp morph skinning selection per-model buffer descriptor set layout (error: %i)\n", __FUNCTION__, result);
      return false;
    }
  }

  {
    /* assimp level */
    VkDescriptorSetLayoutBinding assimpUboBind{};
    assimpUboBind.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    assimpUboBind.binding = 0;
    assimpUboBind.descriptorCount = 1;
    assimpUboBind.pImmutableSamplers = nullptr;
    assimpUboBind.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutBinding assimpSsboBind{};
    assimpSsboBind.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    assimpSsboBind.binding = 1;
    assimpSsboBind.descriptorCount = 1;
    assimpSsboBind.pImmutableSamplers = nullptr;
    assimpSsboBind.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    std::vector<VkDescriptorSetLayoutBinding> assimpBindings = { assimpUboBind, assimpSsboBind };

    VkDescriptorSetLayoutCreateInfo assimpCreateInfo{};
    assimpCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    assimpCreateInfo.bindingCount = static_cast<uint32_t>(assimpBindings.size());
    assimpCreateInfo.pBindings = assimpBindings.data();

    result = vkCreateDescriptorSetLayout(mRenderData.rdVkbDevice.device, &assimpCreateInfo,
      nullptr, &mRenderData.rdAssimpLevelDescriptorLayout);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not create Assimp Level buffer descriptor set layout (error: %i)\n", __FUNCTION__, result);
      return false;
    }
  }

  {
    /* ground mesh */
    VkDescriptorSetLayoutBinding assimpUboBind{};
    assimpUboBind.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    assimpUboBind.binding = 0;
    assimpUboBind.descriptorCount = 1;
    assimpUboBind.pImmutableSamplers = nullptr;
    assimpUboBind.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

    std::vector<VkDescriptorSetLayoutBinding> assimpBindings = { assimpUboBind };

    VkDescriptorSetLayoutCreateInfo assimpCreateInfo{};
    assimpCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    assimpCreateInfo.bindingCount = static_cast<uint32_t>(assimpBindings.size());
    assimpCreateInfo.pBindings = assimpBindings.data();

    result = vkCreateDescriptorSetLayout(mRenderData.rdVkbDevice.device, &assimpCreateInfo,
      nullptr, &mRenderData.rdGroundMeshDescriptorLayout);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not create Assimp ground mesh buffer descriptor set layout (error: %i)\n", __FUNCTION__, result);
      return false;
    }
  }

  {
    /* compute transformation shader, global  */
    VkDescriptorSetLayoutBinding assimpTransformSsboBind{};
    assimpTransformSsboBind.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    assimpTransformSsboBind.binding = 0;
    assimpTransformSsboBind.descriptorCount = 1;
    assimpTransformSsboBind.pImmutableSamplers = nullptr;
    assimpTransformSsboBind.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    VkDescriptorSetLayoutBinding assimpTrsSsboBind{};
    assimpTrsSsboBind.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    assimpTrsSsboBind.binding = 1;
    assimpTrsSsboBind.descriptorCount = 1;
    assimpTrsSsboBind.pImmutableSamplers = nullptr;
    assimpTrsSsboBind.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    std::vector<VkDescriptorSetLayoutBinding> assimpTransformBindings = { assimpTransformSsboBind, assimpTrsSsboBind };

    VkDescriptorSetLayoutCreateInfo assimpTransformCreateInfo{};
    assimpTransformCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    assimpTransformCreateInfo.bindingCount = static_cast<uint32_t>(assimpTransformBindings.size());
    assimpTransformCreateInfo.pBindings = assimpTransformBindings.data();

    result = vkCreateDescriptorSetLayout(mRenderData.rdVkbDevice.device, &assimpTransformCreateInfo,
      nullptr, &mRenderData.rdAssimpComputeTransformDescriptorLayout);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not create Assimp transform global compute buffer descriptor set layout (error: %i)\n", __FUNCTION__, result);
      return false;
    }
  }

  {
    /* compute transformation shader, per-model  */
    VkDescriptorSetLayoutBinding assimpAnimLookupSsboBind{};
    assimpAnimLookupSsboBind.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    assimpAnimLookupSsboBind.binding = 0;
    assimpAnimLookupSsboBind.descriptorCount = 1;
    assimpAnimLookupSsboBind.pImmutableSamplers = nullptr;
    assimpAnimLookupSsboBind.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    VkDescriptorSetLayoutCreateInfo assimpTransformPerModelCreateInfo{};
    assimpTransformPerModelCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    assimpTransformPerModelCreateInfo.bindingCount = 1;
    assimpTransformPerModelCreateInfo.pBindings = &assimpAnimLookupSsboBind;

    result = vkCreateDescriptorSetLayout(mRenderData.rdVkbDevice.device, &assimpTransformPerModelCreateInfo,
      nullptr, &mRenderData.rdAssimpComputeTransformPerModelDescriptorLayout);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not create Assimp transform per model compute buffer descriptor set layout (error: %i)\n", __FUNCTION__, result);
      return false;
    }
  }

  {
    /* compute matrix multiplication shader, global data */
    VkDescriptorSetLayoutBinding assimpTrsSsboBind{};
    assimpTrsSsboBind.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    assimpTrsSsboBind.binding = 0;
    assimpTrsSsboBind.descriptorCount = 1;
    assimpTrsSsboBind.pImmutableSamplers = nullptr;
    assimpTrsSsboBind.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    VkDescriptorSetLayoutBinding assimpNodeMatricesSsboBind{};
    assimpNodeMatricesSsboBind.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    assimpNodeMatricesSsboBind.binding = 1;
    assimpNodeMatricesSsboBind.descriptorCount = 1;
    assimpNodeMatricesSsboBind.pImmutableSamplers = nullptr;
    assimpNodeMatricesSsboBind.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    std::vector<VkDescriptorSetLayoutBinding> assimpMatMultBindings =
      { assimpTrsSsboBind,assimpNodeMatricesSsboBind };

    VkDescriptorSetLayoutCreateInfo assimpMatrixMultCreateInfo{};
    assimpMatrixMultCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    assimpMatrixMultCreateInfo.bindingCount = static_cast<uint32_t>(assimpMatMultBindings.size());
    assimpMatrixMultCreateInfo.pBindings = assimpMatMultBindings.data();

    result = vkCreateDescriptorSetLayout(mRenderData.rdVkbDevice.device, &assimpMatrixMultCreateInfo,
      nullptr, &mRenderData.rdAssimpComputeMatrixMultDescriptorLayout);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not create Assimp matrix multiplication global compute buffer descriptor set layout (error: %i)\n", __FUNCTION__, result);
      return false;
    }
  }

  {
    /* compute matrix multiplication shader, per-model data */
    VkDescriptorSetLayoutBinding assimpParentMatrixSsboBind{};
    assimpParentMatrixSsboBind.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    assimpParentMatrixSsboBind.binding = 0;
    assimpParentMatrixSsboBind.descriptorCount = 1;
    assimpParentMatrixSsboBind.pImmutableSamplers = nullptr;
    assimpParentMatrixSsboBind.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    VkDescriptorSetLayoutBinding assimpBoneOffsetSsboBind{};
    assimpBoneOffsetSsboBind.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    assimpBoneOffsetSsboBind.binding = 1;
    assimpBoneOffsetSsboBind.descriptorCount = 1;
    assimpBoneOffsetSsboBind.pImmutableSamplers = nullptr;
    assimpBoneOffsetSsboBind.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    const std::array bindings{assimpParentMatrixSsboBind, assimpBoneOffsetSsboBind};
    VkDescriptorSetLayoutCreateInfo assimpMatrixMultPerModelCreateInfo{};
    assimpMatrixMultPerModelCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    assimpMatrixMultPerModelCreateInfo.bindingCount = static_cast<uint32_t>(bindings.size());
    assimpMatrixMultPerModelCreateInfo.pBindings = bindings.data();

    result = vkCreateDescriptorSetLayout(mRenderData.rdVkbDevice.device, &assimpMatrixMultPerModelCreateInfo,
      nullptr, &mRenderData.rdAssimpComputeMatrixMultPerModelDescriptorLayout);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not create Assimp matrix multiplication per-model compute buffer descriptor set layout (error: %i)\n", __FUNCTION__, result);
      return false;
    }
  }

  {
    /* line shader */
    VkDescriptorSetLayoutBinding assimpUboBind{};
    assimpUboBind.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    assimpUboBind.binding = 0;
    assimpUboBind.descriptorCount = 1;
    assimpUboBind.pImmutableSamplers = nullptr;
    assimpUboBind.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

    std::vector<VkDescriptorSetLayoutBinding> assimpBindings = { assimpUboBind };

    VkDescriptorSetLayoutCreateInfo assimpCreateInfo{};
    assimpCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    assimpCreateInfo.bindingCount = static_cast<uint32_t>(assimpBindings.size());
    assimpCreateInfo.pBindings = assimpBindings.data();

    result = vkCreateDescriptorSetLayout(mRenderData.rdVkbDevice.device, &assimpCreateInfo,
      nullptr, &mRenderData.rdLineDescriptorLayout);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not create Assimp line drawing descriptor set layout (error: %i)\n", __FUNCTION__, result);
      return false;
    }
  }

  {
    /* skybox shader */
    VkDescriptorSetLayoutBinding assimpUboBind{};
    assimpUboBind.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    assimpUboBind.binding = 0;
    assimpUboBind.descriptorCount = 1;
    assimpUboBind.pImmutableSamplers = nullptr;
    assimpUboBind.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo assimpSkyboxCreateInfo{};
    assimpSkyboxCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    assimpSkyboxCreateInfo.bindingCount = 1;
    assimpSkyboxCreateInfo.pBindings = &assimpUboBind;

    result = vkCreateDescriptorSetLayout(mRenderData.rdVkbDevice.device, &assimpSkyboxCreateInfo,
      nullptr, &mRenderData.rdSkyboxDescriptorLayout);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not create Assimp skybox descriptor set layout (error: %i)\n", __FUNCTION__, result);
      return false;
    }
  }

  return true;
}

bool VkRenderer::createDescriptorSets() {
  {
    /* non-animated models */
    VkDescriptorSetAllocateInfo descriptorAllocateInfo{};
    descriptorAllocateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    descriptorAllocateInfo.descriptorPool = mRenderData.rdDescriptorPool;
    descriptorAllocateInfo.descriptorSetCount = 1;
    descriptorAllocateInfo.pSetLayouts = &mRenderData.rdAssimpDescriptorLayout;

    VkResult result = vkAllocateDescriptorSets(mRenderData.rdVkbDevice.device, &descriptorAllocateInfo,
        &mRenderData.rdAssimpDescriptorSet);
     if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not allocate Assimp descriptor set (error: %i)\n", __FUNCTION__, result);
      return false;
    }
  }

  {
    /* animated models */
    VkDescriptorSetAllocateInfo skinningDescriptorAllocateInfo{};
    skinningDescriptorAllocateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    skinningDescriptorAllocateInfo.descriptorPool = mRenderData.rdDescriptorPool;
    skinningDescriptorAllocateInfo.descriptorSetCount = 1;
    skinningDescriptorAllocateInfo.pSetLayouts = &mRenderData.rdAssimpSkinningDescriptorLayout;

    VkResult result = vkAllocateDescriptorSets(mRenderData.rdVkbDevice.device, &skinningDescriptorAllocateInfo,
      &mRenderData.rdAssimpSkinningDescriptorSet);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not allocate Assimp Skinning descriptor set (error: %i)\n", __FUNCTION__, result);
      return false;
    }
  }

  {
    /* selection, non-animated models */
    VkDescriptorSetAllocateInfo selectionDescriptorAllocateInfo{};
    selectionDescriptorAllocateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    selectionDescriptorAllocateInfo.descriptorPool = mRenderData.rdDescriptorPool;
    selectionDescriptorAllocateInfo.descriptorSetCount = 1;
    selectionDescriptorAllocateInfo.pSetLayouts = &mRenderData.rdAssimpSelectionDescriptorLayout;

    VkResult result = vkAllocateDescriptorSets(mRenderData.rdVkbDevice.device, &selectionDescriptorAllocateInfo,
      &mRenderData.rdAssimpSelectionDescriptorSet);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not allocate Assimp selection descriptor set (error: %i)\n", __FUNCTION__, result);
      return false;
    }
  }

  {
    /* selection, animated models */
    VkDescriptorSetAllocateInfo skinningSelectionDescriptorAllocateInfo{};
    skinningSelectionDescriptorAllocateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    skinningSelectionDescriptorAllocateInfo.descriptorPool = mRenderData.rdDescriptorPool;
    skinningSelectionDescriptorAllocateInfo.descriptorSetCount = 1;
    skinningSelectionDescriptorAllocateInfo.pSetLayouts = &mRenderData.rdAssimpSkinningSelectionDescriptorLayout;

    VkResult result = vkAllocateDescriptorSets(mRenderData.rdVkbDevice.device, &skinningSelectionDescriptorAllocateInfo,
      &mRenderData.rdAssimpSkinningSelectionDescriptorSet);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not allocate Assimp skinning selection descriptor set (error: %i)\n", __FUNCTION__, result);
      return false;
    }
  }

  {
    /* animated and morphed models */
    VkDescriptorSetAllocateInfo skinningMorphDescriptorAllocateInfo{};
    skinningMorphDescriptorAllocateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    skinningMorphDescriptorAllocateInfo.descriptorPool = mRenderData.rdDescriptorPool;
    skinningMorphDescriptorAllocateInfo.descriptorSetCount = 1;
    skinningMorphDescriptorAllocateInfo.pSetLayouts = &mRenderData.rdAssimpSkinningMorphDescriptorLayout;

    VkResult result = vkAllocateDescriptorSets(mRenderData.rdVkbDevice.device, &skinningMorphDescriptorAllocateInfo,
      &mRenderData.rdAssimpSkinningMorphDescriptorSet);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not allocate Assimp morph skinning descriptor set (error: %i)\n", __FUNCTION__, result);
      return false;
    }
  }

  {
    /* selection, animated and morphed models */
    VkDescriptorSetAllocateInfo skinningMorphSelectionDescriptorAllocateInfo{};
    skinningMorphSelectionDescriptorAllocateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    skinningMorphSelectionDescriptorAllocateInfo.descriptorPool = mRenderData.rdDescriptorPool;
    skinningMorphSelectionDescriptorAllocateInfo.descriptorSetCount = 1;
    skinningMorphSelectionDescriptorAllocateInfo.pSetLayouts = &mRenderData.rdAssimpSkinningMorphSelectionDescriptorLayout;

    VkResult result = vkAllocateDescriptorSets(mRenderData.rdVkbDevice.device, &skinningMorphSelectionDescriptorAllocateInfo,
      &mRenderData.rdAssimpSkinningMorphSelectionDescriptorSet);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not allocate Assimp morph skinning selection descriptor set (error: %i)\n", __FUNCTION__, result);
      return false;
    }
  }

  {
    /* level */
    VkDescriptorSetAllocateInfo levelDescriptorAllocateInfo{};
    levelDescriptorAllocateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    levelDescriptorAllocateInfo.descriptorPool = mRenderData.rdDescriptorPool;
    levelDescriptorAllocateInfo.descriptorSetCount = 1;
    levelDescriptorAllocateInfo.pSetLayouts = &mRenderData.rdAssimpLevelDescriptorLayout;

    VkResult result = vkAllocateDescriptorSets(mRenderData.rdVkbDevice.device, &levelDescriptorAllocateInfo,
      &mRenderData.rdAssimpLevelDescriptorSet);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not allocate Assimp Level descriptor set (error: %i)\n", __FUNCTION__, result);
      return false;
    }
  }

  {
    /* ground-mesh drawing */
    VkDescriptorSetAllocateInfo lineAllocateInfo{};
    lineAllocateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    lineAllocateInfo.descriptorPool = mRenderData.rdDescriptorPool;
    lineAllocateInfo.descriptorSetCount = 1;
    lineAllocateInfo.pSetLayouts = &mRenderData.rdGroundMeshDescriptorLayout;

    VkResult result = vkAllocateDescriptorSets(mRenderData.rdVkbDevice.device, &lineAllocateInfo,
      &mRenderData.rdGroundMeshDescriptorSet);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not allocate Assimp ground-mesh drawing descriptor set (error: %i)\n", __FUNCTION__, result);
      return false;
    }
  }

  {
    /* compute transform. global data */
    VkDescriptorSetAllocateInfo computeTransformDescriptorAllocateInfo{};
    computeTransformDescriptorAllocateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    computeTransformDescriptorAllocateInfo.descriptorPool = mRenderData.rdDescriptorPool;
    computeTransformDescriptorAllocateInfo.descriptorSetCount = 1;
    computeTransformDescriptorAllocateInfo.pSetLayouts = &mRenderData.rdAssimpComputeTransformDescriptorLayout;

    VkResult result = vkAllocateDescriptorSets(mRenderData.rdVkbDevice.device, &computeTransformDescriptorAllocateInfo,
      &mRenderData.rdAssimpComputeTransformDescriptorSet);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not allocate Assimp Transform Compute descriptor set (error: %i)\n", __FUNCTION__, result);
      return false;
    }
  }

  {
    /* matrix multiplication, global data */
    VkDescriptorSetAllocateInfo computeMatrixMultDescriptorAllocateInfo{};
    computeMatrixMultDescriptorAllocateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    computeMatrixMultDescriptorAllocateInfo.descriptorPool = mRenderData.rdDescriptorPool;
    computeMatrixMultDescriptorAllocateInfo.descriptorSetCount = 1;
    computeMatrixMultDescriptorAllocateInfo.pSetLayouts = &mRenderData.rdAssimpComputeMatrixMultDescriptorLayout;

    VkResult result = vkAllocateDescriptorSets(mRenderData.rdVkbDevice.device, &computeMatrixMultDescriptorAllocateInfo,
      &mRenderData.rdAssimpComputeMatrixMultDescriptorSet);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not allocate Assimp Matrix Mult Compute descriptor set (error: %i)\n", __FUNCTION__, result);
      return false;
    }
  }

  {
    /* matrix multiplication inverse kinematics, global data */
    VkDescriptorSetAllocateInfo computeMatrixMultIKDescriptorAllocateInfo{};
    computeMatrixMultIKDescriptorAllocateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    computeMatrixMultIKDescriptorAllocateInfo.descriptorPool = mRenderData.rdDescriptorPool;
    computeMatrixMultIKDescriptorAllocateInfo.descriptorSetCount = 1;
    computeMatrixMultIKDescriptorAllocateInfo.pSetLayouts = &mRenderData.rdAssimpComputeMatrixMultDescriptorLayout;

    VkResult result = vkAllocateDescriptorSets(mRenderData.rdVkbDevice.device, &computeMatrixMultIKDescriptorAllocateInfo,
      &mRenderData.rdAssimpComputeIKDescriptorSet);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not allocate Assimp Inverse Kinematics Matrix Mult Compute descriptor set (error: %i)\n",
        __FUNCTION__, result);
      return false;
    }
  }

  {
    /* line-drawing */
    VkDescriptorSetAllocateInfo lineAllocateInfo{};
    lineAllocateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    lineAllocateInfo.descriptorPool = mRenderData.rdDescriptorPool;
    lineAllocateInfo.descriptorSetCount = 1;
    lineAllocateInfo.pSetLayouts = &mRenderData.rdLineDescriptorLayout;

    VkResult result = vkAllocateDescriptorSets(mRenderData.rdVkbDevice.device, &lineAllocateInfo,
      &mRenderData.rdLineDescriptorSet);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not allocate Assimp line-drawing descriptor set (error: %i)\n", __FUNCTION__, result);
      return false;
    }
  }

  {
    /* skybox */
    VkDescriptorSetAllocateInfo skyboxAllocateInfo{};
    skyboxAllocateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    skyboxAllocateInfo.descriptorPool = mRenderData.rdDescriptorPool;
    skyboxAllocateInfo.descriptorSetCount = 1;
    skyboxAllocateInfo.pSetLayouts = &mRenderData.rdSkyboxDescriptorLayout;

    VkResult result = vkAllocateDescriptorSets(mRenderData.rdVkbDevice.device, &skyboxAllocateInfo,
      &mRenderData.rdSkyboxDescriptorSet);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: could not allocate Assimp skybox descriptor set (error: %i)\n", __FUNCTION__, result);
      return false;
    }
  }

  updateDescriptorSets();
  updateComputeDescriptorSets();
  updateLevelDescriptorSets();
  updateIKComputeDescriptorSets();

  return true;
}

void VkRenderer::updateDescriptorSets() {
  Logger::log(1, "%s: updating descriptor sets\n", __FUNCTION__);
  /* we must update the descriptor sets whenever the buffer size has changed */
  {
    /* non-animated shader */
    VkDescriptorBufferInfo matrixInfo{};
    matrixInfo.buffer = mPerspectiveViewMatrixUBO.buffer;
    matrixInfo.offset = 0;
    matrixInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo worldPosInfo{};
    worldPosInfo.buffer = mShaderModelRootMatrixBuffer.buffer;
    worldPosInfo.offset = 0;
    worldPosInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo selectionInfo{};
    selectionInfo.buffer = mInstanceAppearanceBuffer.buffer;
    selectionInfo.offset = 0;
    selectionInfo.range = VK_WHOLE_SIZE;

    VkWriteDescriptorSet matrixWriteDescriptorSet{};
    matrixWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    matrixWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    matrixWriteDescriptorSet.dstSet = mRenderData.rdAssimpDescriptorSet;
    matrixWriteDescriptorSet.dstBinding = 0;
    matrixWriteDescriptorSet.descriptorCount = 1;
    matrixWriteDescriptorSet.pBufferInfo = &matrixInfo;

    VkWriteDescriptorSet posWriteDescriptorSet{};
    posWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    posWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    posWriteDescriptorSet.dstSet = mRenderData.rdAssimpDescriptorSet;
    posWriteDescriptorSet.dstBinding = 1;
    posWriteDescriptorSet.descriptorCount = 1;
    posWriteDescriptorSet.pBufferInfo = &worldPosInfo;

    VkWriteDescriptorSet selectionWriteDescriptorSet{};
    selectionWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    selectionWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    selectionWriteDescriptorSet.dstSet = mRenderData.rdAssimpDescriptorSet;
    selectionWriteDescriptorSet.dstBinding = 2;
    selectionWriteDescriptorSet.descriptorCount = 1;
    selectionWriteDescriptorSet.pBufferInfo = &selectionInfo;

    std::vector<VkWriteDescriptorSet> writeDescriptorSets =
       { matrixWriteDescriptorSet, posWriteDescriptorSet, selectionWriteDescriptorSet };

    vkUpdateDescriptorSets(mRenderData.rdVkbDevice.device, static_cast<uint32_t>(writeDescriptorSets.size()),
       writeDescriptorSets.data(), 0, nullptr);
  }

  {
    /* animated shader */
    VkDescriptorBufferInfo matrixInfo{};
    matrixInfo.buffer = mPerspectiveViewMatrixUBO.buffer;
    matrixInfo.offset = 0;
    matrixInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo boneMatrixInfo{};
    boneMatrixInfo.buffer = mShaderBoneMatrixBuffer.buffer;
    boneMatrixInfo.offset = 0;
    boneMatrixInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo worldPosInfo{};
    worldPosInfo.buffer = mShaderModelRootMatrixBuffer.buffer;
    worldPosInfo.offset = 0;
    worldPosInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo selectionInfo{};
    selectionInfo.buffer = mInstanceAppearanceBuffer.buffer;
    selectionInfo.offset = 0;
    selectionInfo.range = VK_WHOLE_SIZE;

    VkWriteDescriptorSet matrixWriteDescriptorSet{};
    matrixWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    matrixWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    matrixWriteDescriptorSet.dstSet = mRenderData.rdAssimpSkinningDescriptorSet;
    matrixWriteDescriptorSet.dstBinding = 0;
    matrixWriteDescriptorSet.descriptorCount = 1;
    matrixWriteDescriptorSet.pBufferInfo = &matrixInfo;

    VkWriteDescriptorSet boneMatrixWriteDescriptorSet{};
    boneMatrixWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    boneMatrixWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    boneMatrixWriteDescriptorSet.dstSet = mRenderData.rdAssimpSkinningDescriptorSet;
    boneMatrixWriteDescriptorSet.dstBinding = 1;
    boneMatrixWriteDescriptorSet.descriptorCount = 1;
    boneMatrixWriteDescriptorSet.pBufferInfo = &boneMatrixInfo;

    VkWriteDescriptorSet posWriteDescriptorSet{};
    posWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    posWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    posWriteDescriptorSet.dstSet = mRenderData.rdAssimpSkinningDescriptorSet;
    posWriteDescriptorSet.dstBinding = 2;
    posWriteDescriptorSet.descriptorCount = 1;
    posWriteDescriptorSet.pBufferInfo = &worldPosInfo;

    VkWriteDescriptorSet selectionWriteDescriptorSet{};
    selectionWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    selectionWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    selectionWriteDescriptorSet.dstSet = mRenderData.rdAssimpSkinningDescriptorSet;
    selectionWriteDescriptorSet.dstBinding = 3;
    selectionWriteDescriptorSet.descriptorCount = 1;
    selectionWriteDescriptorSet.pBufferInfo = &selectionInfo;

    std::vector<VkWriteDescriptorSet> skinningWriteDescriptorSets =
      { matrixWriteDescriptorSet, boneMatrixWriteDescriptorSet, posWriteDescriptorSet, selectionWriteDescriptorSet };

    vkUpdateDescriptorSets(mRenderData.rdVkbDevice.device, static_cast<uint32_t>(skinningWriteDescriptorSets.size()),
       skinningWriteDescriptorSets.data(), 0, nullptr);
  }

  {
    /* selection shader, non-animated  */
    VkDescriptorBufferInfo matrixInfo{};
    matrixInfo.buffer = mPerspectiveViewMatrixUBO.buffer;
    matrixInfo.offset = 0;
    matrixInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo worldPosInfo{};
    worldPosInfo.buffer = mShaderModelRootMatrixBuffer.buffer;
    worldPosInfo.offset = 0;
    worldPosInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo selectionInfo{};
    selectionInfo.buffer = mInstanceAppearanceBuffer.buffer;
    selectionInfo.offset = 0;
    selectionInfo.range = VK_WHOLE_SIZE;

    VkWriteDescriptorSet matrixWriteDescriptorSet{};
    matrixWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    matrixWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    matrixWriteDescriptorSet.dstSet = mRenderData.rdAssimpSelectionDescriptorSet;
    matrixWriteDescriptorSet.dstBinding = 0;
    matrixWriteDescriptorSet.descriptorCount = 1;
    matrixWriteDescriptorSet.pBufferInfo = &matrixInfo;

    VkWriteDescriptorSet posWriteDescriptorSet{};
    posWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    posWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    posWriteDescriptorSet.dstSet = mRenderData.rdAssimpSelectionDescriptorSet;
    posWriteDescriptorSet.dstBinding = 1;
    posWriteDescriptorSet.descriptorCount = 1;
    posWriteDescriptorSet.pBufferInfo = &worldPosInfo;

    VkWriteDescriptorSet selectionWriteDescriptorSet{};
    selectionWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    selectionWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    selectionWriteDescriptorSet.dstSet = mRenderData.rdAssimpSelectionDescriptorSet;
    selectionWriteDescriptorSet.dstBinding = 2;
    selectionWriteDescriptorSet.descriptorCount = 1;
    selectionWriteDescriptorSet.pBufferInfo = &selectionInfo;

    std::vector<VkWriteDescriptorSet> selectionWriteDescriptorSets =
      { matrixWriteDescriptorSet, posWriteDescriptorSet, selectionWriteDescriptorSet };

    vkUpdateDescriptorSets(mRenderData.rdVkbDevice.device, static_cast<uint32_t>(selectionWriteDescriptorSets.size()),
       selectionWriteDescriptorSets.data(), 0, nullptr);
  }

  {
    /* selection shader, animated  */
    VkDescriptorBufferInfo matrixInfo{};
    matrixInfo.buffer = mPerspectiveViewMatrixUBO.buffer;
    matrixInfo.offset = 0;
    matrixInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo boneMatrixInfo{};
    boneMatrixInfo.buffer = mShaderBoneMatrixBuffer.buffer;
    boneMatrixInfo.offset = 0;
    boneMatrixInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo worldPosInfo{};
    worldPosInfo.buffer = mShaderModelRootMatrixBuffer.buffer;
    worldPosInfo.offset = 0;
    worldPosInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo selectionInfo{};
    selectionInfo.buffer = mInstanceAppearanceBuffer.buffer;
    selectionInfo.offset = 0;
    selectionInfo.range = VK_WHOLE_SIZE;

    VkWriteDescriptorSet matrixWriteDescriptorSet{};
    matrixWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    matrixWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    matrixWriteDescriptorSet.dstSet = mRenderData.rdAssimpSkinningSelectionDescriptorSet;
    matrixWriteDescriptorSet.dstBinding = 0;
    matrixWriteDescriptorSet.descriptorCount = 1;
    matrixWriteDescriptorSet.pBufferInfo = &matrixInfo;

    VkWriteDescriptorSet boneMatrixWriteDescriptorSet{};
    boneMatrixWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    boneMatrixWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    boneMatrixWriteDescriptorSet.dstSet = mRenderData.rdAssimpSkinningSelectionDescriptorSet;
    boneMatrixWriteDescriptorSet.dstBinding = 1;
    boneMatrixWriteDescriptorSet.descriptorCount = 1;
    boneMatrixWriteDescriptorSet.pBufferInfo = &boneMatrixInfo;

    VkWriteDescriptorSet posWriteDescriptorSet{};
    posWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    posWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    posWriteDescriptorSet.dstSet = mRenderData.rdAssimpSkinningSelectionDescriptorSet;
    posWriteDescriptorSet.dstBinding = 2;
    posWriteDescriptorSet.descriptorCount = 1;
    posWriteDescriptorSet.pBufferInfo = &worldPosInfo;

    VkWriteDescriptorSet selectionWriteDescriptorSet{};
    selectionWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    selectionWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    selectionWriteDescriptorSet.dstSet = mRenderData.rdAssimpSkinningSelectionDescriptorSet;
    selectionWriteDescriptorSet.dstBinding = 3;
    selectionWriteDescriptorSet.descriptorCount = 1;
    selectionWriteDescriptorSet.pBufferInfo = &selectionInfo;

    std::vector<VkWriteDescriptorSet> skinningSelectionWriteDescriptorSets =
      { matrixWriteDescriptorSet, boneMatrixWriteDescriptorSet,
        posWriteDescriptorSet, selectionWriteDescriptorSet };

    vkUpdateDescriptorSets(mRenderData.rdVkbDevice.device, static_cast<uint32_t>(skinningSelectionWriteDescriptorSets.size()),
       skinningSelectionWriteDescriptorSets.data(), 0, nullptr);
  }

  {
    /* animated plus morph shader */
    VkDescriptorBufferInfo matrixInfo{};
    matrixInfo.buffer = mPerspectiveViewMatrixUBO.buffer;
    matrixInfo.offset = 0;
    matrixInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo boneMatrixInfo{};
    boneMatrixInfo.buffer = mShaderBoneMatrixBuffer.buffer;
    boneMatrixInfo.offset = 0;
    boneMatrixInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo worldPosInfo{};
    worldPosInfo.buffer = mShaderModelRootMatrixBuffer.buffer;
    worldPosInfo.offset = 0;
    worldPosInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo selectionInfo{};
    selectionInfo.buffer = mInstanceAppearanceBuffer.buffer;
    selectionInfo.offset = 0;
    selectionInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo faceAnimInfo{};
    faceAnimInfo.buffer = mFaceAnimPerInstanceDataBuffer.buffer;
    faceAnimInfo.offset = 0;
    faceAnimInfo.range = VK_WHOLE_SIZE;

    VkWriteDescriptorSet matrixWriteDescriptorSet{};
    matrixWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    matrixWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    matrixWriteDescriptorSet.dstSet = mRenderData.rdAssimpSkinningMorphDescriptorSet;
    matrixWriteDescriptorSet.dstBinding = 0;
    matrixWriteDescriptorSet.descriptorCount = 1;
    matrixWriteDescriptorSet.pBufferInfo = &matrixInfo;

    VkWriteDescriptorSet boneMatrixWriteDescriptorSet{};
    boneMatrixWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    boneMatrixWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    boneMatrixWriteDescriptorSet.dstSet = mRenderData.rdAssimpSkinningMorphDescriptorSet;
    boneMatrixWriteDescriptorSet.dstBinding = 1;
    boneMatrixWriteDescriptorSet.descriptorCount = 1;
    boneMatrixWriteDescriptorSet.pBufferInfo = &boneMatrixInfo;

    VkWriteDescriptorSet posWriteDescriptorSet{};
    posWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    posWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    posWriteDescriptorSet.dstSet = mRenderData.rdAssimpSkinningMorphDescriptorSet;
    posWriteDescriptorSet.dstBinding = 2;
    posWriteDescriptorSet.descriptorCount = 1;
    posWriteDescriptorSet.pBufferInfo = &worldPosInfo;

    VkWriteDescriptorSet selectionWriteDescriptorSet{};
    selectionWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    selectionWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    selectionWriteDescriptorSet.dstSet = mRenderData.rdAssimpSkinningMorphDescriptorSet;
    selectionWriteDescriptorSet.dstBinding = 3;
    selectionWriteDescriptorSet.descriptorCount = 1;
    selectionWriteDescriptorSet.pBufferInfo = &selectionInfo;

    VkWriteDescriptorSet faceAnimWriteDescriptorSet{};
    faceAnimWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    faceAnimWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    faceAnimWriteDescriptorSet.dstSet = mRenderData.rdAssimpSkinningMorphDescriptorSet;
    faceAnimWriteDescriptorSet.dstBinding = 4;
    faceAnimWriteDescriptorSet.descriptorCount = 1;
    faceAnimWriteDescriptorSet.pBufferInfo = &faceAnimInfo;

    std::vector<VkWriteDescriptorSet> skinningWriteDescriptorSets =
      { matrixWriteDescriptorSet, boneMatrixWriteDescriptorSet,
        posWriteDescriptorSet, selectionWriteDescriptorSet, faceAnimWriteDescriptorSet };

    vkUpdateDescriptorSets(mRenderData.rdVkbDevice.device, static_cast<uint32_t>(skinningWriteDescriptorSets.size()),
       skinningWriteDescriptorSets.data(), 0, nullptr);
  }

  {
    /* selection shader, animated plus morph */
    VkDescriptorBufferInfo matrixInfo{};
    matrixInfo.buffer = mPerspectiveViewMatrixUBO.buffer;
    matrixInfo.offset = 0;
    matrixInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo boneMatrixInfo{};
    boneMatrixInfo.buffer = mShaderBoneMatrixBuffer.buffer;
    boneMatrixInfo.offset = 0;
    boneMatrixInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo worldPosInfo{};
    worldPosInfo.buffer = mShaderModelRootMatrixBuffer.buffer;
    worldPosInfo.offset = 0;
    worldPosInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo selectionInfo{};
    selectionInfo.buffer = mInstanceAppearanceBuffer.buffer;
    selectionInfo.offset = 0;
    selectionInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo faceAnimInfo{};
    faceAnimInfo.buffer = mFaceAnimPerInstanceDataBuffer.buffer;
    faceAnimInfo.offset = 0;
    faceAnimInfo.range = VK_WHOLE_SIZE;

    VkWriteDescriptorSet matrixWriteDescriptorSet{};
    matrixWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    matrixWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    matrixWriteDescriptorSet.dstSet = mRenderData.rdAssimpSkinningMorphSelectionDescriptorSet;
    matrixWriteDescriptorSet.dstBinding = 0;
    matrixWriteDescriptorSet.descriptorCount = 1;
    matrixWriteDescriptorSet.pBufferInfo = &matrixInfo;

    VkWriteDescriptorSet boneMatrixWriteDescriptorSet{};
    boneMatrixWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    boneMatrixWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    boneMatrixWriteDescriptorSet.dstSet = mRenderData.rdAssimpSkinningMorphSelectionDescriptorSet;
    boneMatrixWriteDescriptorSet.dstBinding = 1;
    boneMatrixWriteDescriptorSet.descriptorCount = 1;
    boneMatrixWriteDescriptorSet.pBufferInfo = &boneMatrixInfo;

    VkWriteDescriptorSet posWriteDescriptorSet{};
    posWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    posWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    posWriteDescriptorSet.dstSet = mRenderData.rdAssimpSkinningMorphSelectionDescriptorSet;
    posWriteDescriptorSet.dstBinding = 2;
    posWriteDescriptorSet.descriptorCount = 1;
    posWriteDescriptorSet.pBufferInfo = &worldPosInfo;

    VkWriteDescriptorSet selectionWriteDescriptorSet{};
    selectionWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    selectionWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    selectionWriteDescriptorSet.dstSet = mRenderData.rdAssimpSkinningMorphSelectionDescriptorSet;
    selectionWriteDescriptorSet.dstBinding = 3;
    selectionWriteDescriptorSet.descriptorCount = 1;
    selectionWriteDescriptorSet.pBufferInfo = &selectionInfo;

    VkWriteDescriptorSet faceAnimWriteDescriptorSet{};
    faceAnimWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    faceAnimWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    faceAnimWriteDescriptorSet.dstSet = mRenderData.rdAssimpSkinningMorphSelectionDescriptorSet;
    faceAnimWriteDescriptorSet.dstBinding = 4;
    faceAnimWriteDescriptorSet.descriptorCount = 1;
    faceAnimWriteDescriptorSet.pBufferInfo = &faceAnimInfo;

    std::vector<VkWriteDescriptorSet> skinningSelectionWriteDescriptorSets =
    { matrixWriteDescriptorSet, boneMatrixWriteDescriptorSet,
      posWriteDescriptorSet, selectionWriteDescriptorSet, faceAnimWriteDescriptorSet };

      vkUpdateDescriptorSets(mRenderData.rdVkbDevice.device, static_cast<uint32_t>(skinningSelectionWriteDescriptorSets.size()),
        skinningSelectionWriteDescriptorSets.data(), 0, nullptr);
  }

  {
    /* line-drawing shader */
    VkDescriptorBufferInfo matrixInfo{};
    matrixInfo.buffer = mPerspectiveViewMatrixUBO.buffer;
    matrixInfo.offset = 0;
    matrixInfo.range = VK_WHOLE_SIZE;

    VkWriteDescriptorSet matrixWriteDescriptorSet{};
    matrixWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    matrixWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    matrixWriteDescriptorSet.dstSet = mRenderData.rdLineDescriptorSet;
    matrixWriteDescriptorSet.dstBinding = 0;
    matrixWriteDescriptorSet.descriptorCount = 1;
    matrixWriteDescriptorSet.pBufferInfo = &matrixInfo;

    std::vector<VkWriteDescriptorSet> writeDescriptorSets =
    { matrixWriteDescriptorSet };

    vkUpdateDescriptorSets(mRenderData.rdVkbDevice.device, static_cast<uint32_t>(writeDescriptorSets.size()),
      writeDescriptorSets.data(), 0, nullptr);
  }

  {
    /* ground-mesh-drawing shader */
    VkDescriptorBufferInfo matrixInfo{};
    matrixInfo.buffer = mPerspectiveViewMatrixUBO.buffer;
    matrixInfo.offset = 0;
    matrixInfo.range = VK_WHOLE_SIZE;

    VkWriteDescriptorSet matrixWriteDescriptorSet{};
    matrixWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    matrixWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    matrixWriteDescriptorSet.dstSet = mRenderData.rdGroundMeshDescriptorSet;
    matrixWriteDescriptorSet.dstBinding = 0;
    matrixWriteDescriptorSet.descriptorCount = 1;
    matrixWriteDescriptorSet.pBufferInfo = &matrixInfo;

    std::vector<VkWriteDescriptorSet> writeDescriptorSets =
    { matrixWriteDescriptorSet };

    vkUpdateDescriptorSets(mRenderData.rdVkbDevice.device, static_cast<uint32_t>(writeDescriptorSets.size()),
      writeDescriptorSets.data(), 0, nullptr);
  }

  {
    /* skybox shader */
    VkDescriptorBufferInfo matrixInfo{};
    matrixInfo.buffer = mPerspectiveViewMatrixUBO.buffer;
    matrixInfo.offset = 0;
    matrixInfo.range = VK_WHOLE_SIZE;

    VkWriteDescriptorSet matrixWriteDescriptorSet{};
    matrixWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    matrixWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    matrixWriteDescriptorSet.dstSet = mRenderData.rdSkyboxDescriptorSet;
    matrixWriteDescriptorSet.dstBinding = 0;
    matrixWriteDescriptorSet.descriptorCount = 1;
    matrixWriteDescriptorSet.pBufferInfo = &matrixInfo;

    std::vector<VkWriteDescriptorSet> writeDescriptorSets =
      { matrixWriteDescriptorSet };

    vkUpdateDescriptorSets(mRenderData.rdVkbDevice.device, static_cast<uint32_t>(writeDescriptorSets.size()),
      writeDescriptorSets.data(), 0, nullptr);
  }
}

void VkRenderer::updateComputeDescriptorSets() {
  Logger::log(1, "%s: updating compute descriptor sets\n", __FUNCTION__);
  {
    /* transform compute shader */
    VkDescriptorBufferInfo transformInfo{};
    transformInfo.buffer = mPerInstanceAnimDataBuffer.buffer;
    transformInfo.offset = 0;
    transformInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo trsInfo{};
    trsInfo.buffer = mShaderTRSMatrixBuffer.buffer;
    trsInfo.offset = 0;
    trsInfo.range = VK_WHOLE_SIZE;

    VkWriteDescriptorSet transformWriteDescriptorSet{};
    transformWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    transformWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    transformWriteDescriptorSet.dstSet = mRenderData.rdAssimpComputeTransformDescriptorSet;
    transformWriteDescriptorSet.dstBinding = 0;
    transformWriteDescriptorSet.descriptorCount = 1;
    transformWriteDescriptorSet.pBufferInfo = &transformInfo;

    VkWriteDescriptorSet trsWriteDescriptorSet{};
    trsWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    trsWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    trsWriteDescriptorSet.dstSet = mRenderData.rdAssimpComputeTransformDescriptorSet;
    trsWriteDescriptorSet.dstBinding = 1;
    trsWriteDescriptorSet.descriptorCount = 1;
    trsWriteDescriptorSet.pBufferInfo = &trsInfo;

    std::vector<VkWriteDescriptorSet> transformWriteDescriptorSets =
      { transformWriteDescriptorSet, trsWriteDescriptorSet };

    vkUpdateDescriptorSets(mRenderData.rdVkbDevice.device, static_cast<uint32_t>(transformWriteDescriptorSets.size()),
       transformWriteDescriptorSets.data(), 0, nullptr);
  }

  {
    /* matrix multiplication compute shader, global data */
    VkDescriptorBufferInfo trsInfo{};
    trsInfo.buffer = mShaderTRSMatrixBuffer.buffer;
    trsInfo.offset = 0;
    trsInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo boneMatrixInfo{};
    boneMatrixInfo.buffer = mShaderBoneMatrixBuffer.buffer;
    boneMatrixInfo.offset = 0;
    boneMatrixInfo.range = VK_WHOLE_SIZE;

    VkWriteDescriptorSet trsWriteDescriptorSet{};
    trsWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    trsWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    trsWriteDescriptorSet.dstSet = mRenderData.rdAssimpComputeMatrixMultDescriptorSet;
    trsWriteDescriptorSet.dstBinding = 0;
    trsWriteDescriptorSet.descriptorCount = 1;
    trsWriteDescriptorSet.pBufferInfo = &trsInfo;

    VkWriteDescriptorSet boneMatrixWriteDescriptorSet{};
    boneMatrixWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    boneMatrixWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    boneMatrixWriteDescriptorSet.dstSet = mRenderData.rdAssimpComputeMatrixMultDescriptorSet;
    boneMatrixWriteDescriptorSet.dstBinding = 1;
    boneMatrixWriteDescriptorSet.descriptorCount = 1;
    boneMatrixWriteDescriptorSet.pBufferInfo = &boneMatrixInfo;

    std::vector<VkWriteDescriptorSet> matrixMultWriteDescriptorSets =
      { trsWriteDescriptorSet, boneMatrixWriteDescriptorSet };

    vkUpdateDescriptorSets(mRenderData.rdVkbDevice.device, static_cast<uint32_t>(matrixMultWriteDescriptorSets.size()),
       matrixMultWriteDescriptorSets.data(), 0, nullptr);
  }
}

void VkRenderer::updateLevelDescriptorSets() {
  Logger::log(1, "%s: updating level descriptor sets\n", __FUNCTION__);
  {
    /* level shader */
    VkDescriptorBufferInfo matrixInfo{};
    matrixInfo.buffer = mPerspectiveViewMatrixUBO.buffer;
    matrixInfo.offset = 0;
    matrixInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo worldPosInfo{};
    worldPosInfo.buffer = mShaderLevelRootMatrixBuffer.buffer;
    worldPosInfo.offset = 0;
    worldPosInfo.range = VK_WHOLE_SIZE;

    VkWriteDescriptorSet matrixWriteDescriptorSet{};
    matrixWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    matrixWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    matrixWriteDescriptorSet.dstSet = mRenderData.rdAssimpLevelDescriptorSet;
    matrixWriteDescriptorSet.dstBinding = 0;
    matrixWriteDescriptorSet.descriptorCount = 1;
    matrixWriteDescriptorSet.pBufferInfo = &matrixInfo;

    VkWriteDescriptorSet posWriteDescriptorSet{};
    posWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    posWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    posWriteDescriptorSet.dstSet = mRenderData.rdAssimpLevelDescriptorSet;
    posWriteDescriptorSet.dstBinding = 1;
    posWriteDescriptorSet.descriptorCount = 1;
    posWriteDescriptorSet.pBufferInfo = &worldPosInfo;

    std::vector<VkWriteDescriptorSet> writeDescriptorSets =
    { matrixWriteDescriptorSet, posWriteDescriptorSet };

    vkUpdateDescriptorSets(mRenderData.rdVkbDevice.device, static_cast<uint32_t>(writeDescriptorSets.size()),
      writeDescriptorSets.data(), 0, nullptr);
  }
}

void VkRenderer::updateIKComputeDescriptorSets() {
  Logger::log(1, "%s: updating IK descriptor sets\n", __FUNCTION__);
  {
    /* matrix multiplication inverse kinematics compute shader, global data */
    VkDescriptorBufferInfo trsInfo{};
    trsInfo.buffer = mIKTRSMatrixBuffer.buffer;
    trsInfo.offset = 0;
    trsInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo boneMatrixInfo{};
    boneMatrixInfo.buffer = mIKBoneMatrixBuffer.buffer;
    boneMatrixInfo.offset = 0;
    boneMatrixInfo.range = VK_WHOLE_SIZE;

    VkWriteDescriptorSet trsWriteDescriptorSet{};
    trsWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    trsWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    trsWriteDescriptorSet.dstSet = mRenderData.rdAssimpComputeIKDescriptorSet;
    trsWriteDescriptorSet.dstBinding = 0;
    trsWriteDescriptorSet.descriptorCount = 1;
    trsWriteDescriptorSet.pBufferInfo = &trsInfo;

    VkWriteDescriptorSet boneMatrixWriteDescriptorSet{};
    boneMatrixWriteDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    boneMatrixWriteDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    boneMatrixWriteDescriptorSet.dstSet = mRenderData.rdAssimpComputeIKDescriptorSet;
    boneMatrixWriteDescriptorSet.dstBinding = 1;
    boneMatrixWriteDescriptorSet.descriptorCount = 1;
    boneMatrixWriteDescriptorSet.pBufferInfo = &boneMatrixInfo;

    std::vector<VkWriteDescriptorSet> matrixMultWriteDescriptorSets =
      { trsWriteDescriptorSet, boneMatrixWriteDescriptorSet };

    vkUpdateDescriptorSets(mRenderData.rdVkbDevice.device, static_cast<uint32_t>(matrixMultWriteDescriptorSets.size()),
       matrixMultWriteDescriptorSets.data(), 0, nullptr);
  }
}

bool VkRenderer::createDepthBuffer() {
  VkExtent3D depthImageExtent = {
        mRenderData.rdVkbSwapchain.extent.width,
        mRenderData.rdVkbSwapchain.extent.height,
        1
  };

  mRenderData.rdDepthFormat = VK_FORMAT_D32_SFLOAT;

  VkImageCreateInfo depthImageInfo{};
  depthImageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
  depthImageInfo.imageType = VK_IMAGE_TYPE_2D;
  depthImageInfo.format = mRenderData.rdDepthFormat;
  depthImageInfo.extent = depthImageExtent;
  depthImageInfo.mipLevels = 1;
  depthImageInfo.arrayLayers = 1;
  depthImageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
  depthImageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
  depthImageInfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
  if (mRenderData.rdSsaoSupported) {
    VkImageFormatProperties properties{};
    const auto physical = mRenderData.rdVkbPhysicalDevice.physical_device;
    if (vkGetPhysicalDeviceImageFormatProperties(physical, mRenderData.rdDepthFormat, VK_IMAGE_TYPE_2D,
          VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, 0, &properties) != VK_SUCCESS ||
        vkGetPhysicalDeviceImageFormatProperties(physical, mRenderData.rdDepthFormat, VK_IMAGE_TYPE_2D,
          VK_IMAGE_TILING_OPTIMAL, depthImageInfo.usage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, 0, &properties) != VK_SUCCESS) {
      mRenderData.rdSsaoSupported = false;
    } else {
      depthImageInfo.usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    }
  }

  VmaAllocationCreateInfo depthAllocInfo{};
  depthAllocInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;
  depthAllocInfo.requiredFlags = VkMemoryPropertyFlags(VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

  VkResult result = vmaCreateImage(mRenderData.rdAllocator, &depthImageInfo, &depthAllocInfo, &mRenderData.rdDepthImage, &mRenderData.rdDepthImageAlloc, nullptr);
  if (result != VK_SUCCESS) {
    Logger::log(1, "%s error: could not allocate depth buffer memory (error: %i)\n", __FUNCTION__, result);
    return false;
  }

  VkImageViewCreateInfo depthImageViewinfo{};
  depthImageViewinfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
  depthImageViewinfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
  depthImageViewinfo.image = mRenderData.rdDepthImage;
  depthImageViewinfo.format = mRenderData.rdDepthFormat;
  depthImageViewinfo.subresourceRange.baseMipLevel = 0;
  depthImageViewinfo.subresourceRange.levelCount = 1;
  depthImageViewinfo.subresourceRange.baseArrayLayer = 0;
  depthImageViewinfo.subresourceRange.layerCount = 1;
  depthImageViewinfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;

  result = vkCreateImageView(mRenderData.rdVkbDevice.device, &depthImageViewinfo, nullptr, &mRenderData.rdDepthImageView);
  if (result != VK_SUCCESS) {
    Logger::log(1, "%s error: could not create depth buffer image view (error: %i)\n", __FUNCTION__, result);
    return false;
  }

  VkImageCreateInfo normalImageInfo = depthImageInfo;
  normalImageInfo.format = VkRenderData::rdSceneNormalFormat;
  normalImageInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
  if (mRenderData.rdSsaoSupported) normalImageInfo.usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  result = vmaCreateImage(mRenderData.rdAllocator, &normalImageInfo, &depthAllocInfo,
    &mRenderData.rdSceneNormalImage, &mRenderData.rdSceneNormalAlloc, nullptr);
  if (result != VK_SUCCESS) {
    Logger::log(1, "%s error: could not allocate scene normal buffer (%i)\n", __FUNCTION__, result);
    return false;
  }
  auto normalView = depthImageViewinfo;
  normalView.image = mRenderData.rdSceneNormalImage;
  normalView.format = normalImageInfo.format;
  normalView.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
  result = vkCreateImageView(mRenderData.rdVkbDevice.device, &normalView, nullptr, &mRenderData.rdSceneNormalView);
  if (result != VK_SUCCESS) {
    Logger::log(1, "%s error: could not create scene normal view (%i)\n", __FUNCTION__, result);
    return false;
  }
  return true;
}

bool VkRenderer::createSelectionImage() {
  VkExtent3D selectionImageExtent = {
        mRenderData.rdVkbSwapchain.extent.width,
        mRenderData.rdVkbSwapchain.extent.height,
        1
  };

  mRenderData.rdSelectionFormat = VK_FORMAT_R32_SFLOAT;

  VkImageCreateInfo selecImageInfo{};
  selecImageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
  selecImageInfo.imageType = VK_IMAGE_TYPE_2D;
  selecImageInfo.format = mRenderData.rdSelectionFormat;
  selecImageInfo.extent = selectionImageExtent;
  selecImageInfo.mipLevels = 1;
  selecImageInfo.arrayLayers = 1;
  selecImageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
  selecImageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
  selecImageInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;

  VmaAllocationCreateInfo selectionAllocInfo{};
  selectionAllocInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;
  selectionAllocInfo.requiredFlags = VkMemoryPropertyFlags(VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

  VkResult result = vmaCreateImage(mRenderData.rdAllocator, &selecImageInfo, &selectionAllocInfo,
    &mRenderData.rdSelectionImage, &mRenderData.rdSelectionImageAlloc, nullptr);
  if (result != VK_SUCCESS) {
    Logger::log(1, "%s error: could not allocate selection buffer memory (error: %i)\n", __FUNCTION__, result);
    return false;
  }

  VkImageViewCreateInfo selectionImageViewinfo{};
  selectionImageViewinfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
  selectionImageViewinfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
  selectionImageViewinfo.image = mRenderData.rdSelectionImage;
  selectionImageViewinfo.format = mRenderData.rdSelectionFormat;
  selectionImageViewinfo.subresourceRange.baseMipLevel = 0;
  selectionImageViewinfo.subresourceRange.levelCount = 1;
  selectionImageViewinfo.subresourceRange.baseArrayLayer = 0;
  selectionImageViewinfo.subresourceRange.layerCount = 1;
  selectionImageViewinfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;

  result = vkCreateImageView(mRenderData.rdVkbDevice.device, &selectionImageViewinfo,
    nullptr, &mRenderData.rdSelectionImageView);
  if (result != VK_SUCCESS) {
    Logger::log(1, "%s error: could not create selection buffer image view (error: %i)\n", __FUNCTION__, result);
    return false;
  }
  return true;
}

bool VkRenderer::createSwapchain() {
  vkb::SwapchainBuilder swapChainBuild{mRenderData.rdVkbDevice};
  VkSurfaceFormatKHR surfaceFormat;

  /* set surface to non-sRGB */
  surfaceFormat.colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
  surfaceFormat.format = VK_FORMAT_B8G8R8A8_UNORM;

  /* VK_PRESENT_MODE_FIFO_KHR enables vsync */
  auto  swapChainBuildRet = swapChainBuild
    .set_old_swapchain(mRenderData.rdVkbSwapchain)
    .set_desired_present_mode(VK_PRESENT_MODE_FIFO_KHR)
    .set_desired_format(surfaceFormat)
    .build();

  if (!swapChainBuildRet) {
    Logger::log(1, "%s error: could not init swapchain\n", __FUNCTION__);
    return false;
  }

  auto replacement = swapChainBuildRet.value();
  if (mRenderData.rdVkbSwapchain.swapchain && replacement.image_format != mRenderData.rdVkbSwapchain.image_format) {
    Logger::log(1, "Vulkan: surface format changed; current scene render passes require a restart\n");
    vkb::destroy_swapchain(replacement);
    return false;
  }
  vkb::destroy_swapchain(mRenderData.rdVkbSwapchain);
  mRenderData.rdVkbSwapchain = replacement;
  mRenderData.rdSwapchainImages = swapChainBuildRet.value().get_images().value();
  mRenderData.rdSwapchainImageViews = swapChainBuildRet.value().get_image_views().value();

  return true;
}

bool VkRenderer::recreateSwapchain() {
  /* handle minimize */
  glfwGetFramebufferSize(mRenderData.rdWindow, &mRenderData.rdWidth, &mRenderData.rdHeight);
  while (mRenderData.rdWidth == 0 || mRenderData.rdHeight == 0) {
    if (!mApplicationRunning) return false;
    glfwWaitEvents();
    glfwGetFramebufferSize(mRenderData.rdWindow, &mRenderData.rdWidth, &mRenderData.rdHeight);
  }

  if (vkDeviceWaitIdle(mRenderData.rdVkbDevice.device) != VK_SUCCESS) return false;
  cancelGameUIPointer();
  mSsaoPass.releaseViewport(mRenderData);

  /* cleanup */
  Framebuffer::cleanup(mRenderData);
  SelectionFramebuffer::cleanup(mRenderData);

  vkDestroyImageView(mRenderData.rdVkbDevice.device, mRenderData.rdSelectionImageView, nullptr);
  vmaDestroyImage(mRenderData.rdAllocator, mRenderData.rdSelectionImage, mRenderData.rdSelectionImageAlloc);

  vkDestroyImageView(mRenderData.rdVkbDevice.device, mRenderData.rdSceneNormalView, nullptr);
  vmaDestroyImage(mRenderData.rdAllocator, mRenderData.rdSceneNormalImage, mRenderData.rdSceneNormalAlloc);

  vkDestroyImageView(mRenderData.rdVkbDevice.device, mRenderData.rdDepthImageView, nullptr);
  vmaDestroyImage(mRenderData.rdAllocator, mRenderData.rdDepthImage, mRenderData.rdDepthImageAlloc);

  mRenderData.rdVkbSwapchain.destroy_image_views(mRenderData.rdSwapchainImageViews);
  mRenderData.rdSwapchainImageViews.clear();
  mRenderData.rdSelectionImageView = mRenderData.rdSceneNormalView = mRenderData.rdDepthImageView = VK_NULL_HANDLE;
  mRenderData.rdSelectionImage = mRenderData.rdSceneNormalImage = mRenderData.rdDepthImage = VK_NULL_HANDLE;
  mRenderData.rdSelectionImageAlloc = mRenderData.rdSceneNormalAlloc = mRenderData.rdDepthImageAlloc = nullptr;

  /* and recreate */
  if (!createSwapchain()) {
    Logger::log(1, "%s error: could not recreate swapchain\n", __FUNCTION__);
    return false;
  }

  if (!SyncObjects::resetPresentation(mRenderData)) return false;
  mGameUIRenderer.ResetUploadSlots(mRenderData.rdSwapchainImages.size());

  if (!createDepthBuffer()) {
    Logger::log(1, "%s error: could not recreate depth buffer\n", __FUNCTION__);
    return false;
  }

  if (!createSelectionImage()) {
    Logger::log(1, "%s error: could not recreate selection buffer\n", __FUNCTION__);
    return false;
  }

  if (!createFramebuffer()) {
    Logger::log(1, "%s error: could not recreate framebuffers\n", __FUNCTION__);
    return false;
  }

  return true;
}

bool VkRenderer::createVertexBuffers() {
  if (!VertexBuffer::init(mRenderData, mLineVertexBuffer, 1024)) {
    Logger::log(1, "%s error: could not create line vertex buffer\n", __FUNCTION__);
    return false;
  }

#ifdef GAMEENGINE_PHYSX
  if (!initScriptDebugBuffer()) return false;

  if (!VertexBuffer::init(mRenderData, mAudioPreviewBuffer, 1024) ||
      !VertexBuffer::init(mRenderData, mPhysXBoundaryVertexBuffer, 1024) ||
      !VertexBuffer::init(mRenderData, mPhysXContactTriangleVertexBuffer, 1024)) {
    return false;
  }
#endif
  if (!VertexBuffer::init(mRenderData, mLevelOctreeVertexBuffer, 1024)) {
    Logger::log(1, "%s error: could not create level octree vertex buffer\n", __FUNCTION__);
    return false;
  }

  if (!VertexBuffer::init(mRenderData, mLevelWireframeVertexBuffer, 1024)) {
    Logger::log(1, "%s error: could not create level wireframe vertex buffer\n", __FUNCTION__);
    return false;
  }

  if (!VertexBuffer::init(mRenderData, mIKLinesVertexBuffer, 1024)) {
    Logger::log(1, "%s error: could not create IK Lines vertex buffer\n", __FUNCTION__);
    return false;
  }

  if (!VertexBuffer::init(mRenderData, mGroundMeshVertexBuffer, 1024)) {
    Logger::log(1, "%s error: could not create ground mesh vertex buffer\n", __FUNCTION__);
    return false;
  }

  if (!VertexBuffer::init(mRenderData, mGroundMeshNeighborVertexBuffer, 1024)) {
    Logger::log(1, "%s error: could not create ground mesh neighbor triangles vertex buffer\n", __FUNCTION__);
    return false;
  }

  if (!VertexBuffer::init(mRenderData, mInstancePathVertexBuffer, 1024)) {
    Logger::log(1, "%s error: could not create instance path vertex buffer\n", __FUNCTION__);
    return false;
  }

  if (!VertexBuffer::init(mRenderData, mSkyboxBuffer, 1024)) {
    Logger::log(1, "%s error: could not create skybox vertex buffer\n", __FUNCTION__);
    return false;
  }

  return true;
}

bool VkRenderer::createMatrixUBO() {
  if (!UniformBuffer::init(mRenderData, mPerspectiveViewMatrixUBO)) {
    Logger::log(1, "%s error: could not create matrix uniform buffers\n", __FUNCTION__);
    return false;
  }
  return true;
}

bool VkRenderer::createSSBOs() {
  if (!ShaderStorageBuffer::init(mRenderData, mShaderTRSMatrixBuffer)) {
    Logger::log(1, "%s error: could not create TRS matrices SSBO\n", __FUNCTION__);
    return false;
  }

  if (!ShaderStorageBuffer::init(mRenderData, mShaderModelRootMatrixBuffer)) {
    Logger::log(1, "%s error: could not create nodel root position SSBO\n", __FUNCTION__);
    return false;
  }

  if (!ShaderStorageBuffer::init(mRenderData, mPerInstanceAnimDataBuffer)) {
    Logger::log(1, "%s error: could not create node transform SSBO\n", __FUNCTION__);
    return false;
  }

  /* we must read back data */
  if (!ShaderStorageBuffer::init(mRenderData, mShaderBoneMatrixBuffer)) {
    Logger::log(1, "%s error: could not create bone matrix SSBO\n", __FUNCTION__);
    return false;
  }

  if (!ShaderStorageBuffer::init(mRenderData, mInstanceAppearanceBuffer)) {
    Logger::log(1, "%s error: could not create selection SSBO\n", __FUNCTION__);
    return false;
  }

  /* we must read back data */
  if (!ShaderStorageBuffer::init(mRenderData, mFaceAnimPerInstanceDataBuffer)) {
    Logger::log(1, "%s error: could not create face anim SSBO\n", __FUNCTION__);
    return false;
  }

  if (!ShaderStorageBuffer::init(mRenderData, mShaderLevelRootMatrixBuffer)) {
    Logger::log(1, "%s error: could not create level world pos SSBO\n", __FUNCTION__);
    return false;
  }

  if (!ShaderStorageBuffer::init(mRenderData, mIKBoneMatrixBuffer)) {
    Logger::log(1, "%s error: could not create inverse kinematics matrix SSBO\n", __FUNCTION__);
    return false;
  }

  if (!ShaderStorageBuffer::init(mRenderData, mIKTRSMatrixBuffer)) {
    Logger::log(1, "%s error: could not create inverse kinematics TRS data SSBO\n", __FUNCTION__);
    return false;
  }

  return true;
}

bool VkRenderer::createRenderPass() {
  if (!Renderpass::init(mRenderData, mRenderData.rdLevelRenderpass, true)) {
    Logger::log(1, "%s error: could not level init renderpass\n", __FUNCTION__);
    return false;
  }

  if (!SecondaryRenderpass::init(mRenderData, mRenderData.rdRenderpass, true)) {
    Logger::log(1, "%s error: could not init renderpass\n", __FUNCTION__);
    return false;
  }

  if (!SecondaryRenderpass::init(mRenderData, mRenderData.rdImGuiRenderpass)) {
    Logger::log(1, "%s error: could not init ImGui renderpass\n", __FUNCTION__);
    return false;
  }

  if (!SecondaryRenderpass::init(mRenderData, mRenderData.rdLineRenderpass)) {
    Logger::log(1, "%s error: could not init line drawing renderpass\n", __FUNCTION__);
    return false;
  }

  if (!SelectionRenderpass::init(mRenderData)) {
    Logger::log(1, "%s error: could not init selection renderpass\n", __FUNCTION__);
    return false;
  }
  return true;
}

bool VkRenderer::createPipelineLayouts() {
  /* non-animated model */
  std::vector<VkDescriptorSetLayout> layouts = {
    mRenderData.rdAssimpTextureDescriptorLayout,
    mRenderData.rdAssimpDescriptorLayout };

  std::vector<VkPushConstantRange> pushConstants = { { VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(VkPushConstants) } };

  if (!PipelineLayout::init(mRenderData, mRenderData.rdAssimpPipelineLayout, layouts, pushConstants)) {
    Logger::log(1, "%s error: could not init Assimp pipeline layout\n", __FUNCTION__);
    return false;
  }

  /* animated model, needs push constant */
  std::vector<VkDescriptorSetLayout> skinningLayouts = {
    mRenderData.rdAssimpTextureDescriptorLayout,
    mRenderData.rdAssimpSkinningDescriptorLayout };

  if (!PipelineLayout::init(mRenderData, mRenderData.rdAssimpSkinningPipelineLayout, skinningLayouts, pushConstants)) {
    Logger::log(1, "%s error: could not init Assimp Skinning pipeline layout\n", __FUNCTION__);
    return false;
  }

  /* selection, non-animated */
  std::vector<VkDescriptorSetLayout> selectionLayouts = {
    mRenderData.rdAssimpTextureDescriptorLayout,
    mRenderData.rdAssimpSelectionDescriptorLayout };

  if (!PipelineLayout::init(mRenderData, mRenderData.rdAssimpSelectionPipelineLayout, selectionLayouts, pushConstants)) {
    Logger::log(1, "%s error: could not init Assimp selection pipeline layout\n", __FUNCTION__);
    return false;
  }

  /* selection, animated */
  std::vector<VkDescriptorSetLayout> skinningSelectionLayouts = {
    mRenderData.rdAssimpTextureDescriptorLayout,
    mRenderData.rdAssimpSkinningSelectionDescriptorLayout };

  if (!PipelineLayout::init(mRenderData, mRenderData.rdAssimpSkinningSelectionPipelineLayout, skinningSelectionLayouts, pushConstants)) {
    Logger::log(1, "%s error: could not init Assimp skinning selection pipeline layout\n", __FUNCTION__);
    return false;
  }

  /* animated model plus morph */
  std::vector<VkDescriptorSetLayout> skinningMorphLayouts = {
    mRenderData.rdAssimpTextureDescriptorLayout,
    mRenderData.rdAssimpSkinningMorphDescriptorLayout,
    mRenderData.rdAssimpSkinningMorphPerModelDescriptorLayout };

  if (!PipelineLayout::init(mRenderData, mRenderData.rdAssimpSkinningMorphPipelineLayout, skinningMorphLayouts, pushConstants)) {
    Logger::log(1, "%s error: could not init Assimp morph skinning pipeline layout\n", __FUNCTION__);
    return false;
  }

  /* selection, animated, morphs */
  std::vector<VkDescriptorSetLayout> skinningMorphSelectionLayouts = {
    mRenderData.rdAssimpTextureDescriptorLayout,
    mRenderData.rdAssimpSkinningMorphSelectionDescriptorLayout,
    mRenderData.rdAssimpSkinningMorphPerModelDescriptorLayout };

  if (!PipelineLayout::init(mRenderData, mRenderData.rdAssimpSkinningMorphSelectionPipelineLayout, skinningMorphSelectionLayouts, pushConstants)) {
    Logger::log(1, "%s error: could not init Assimp morph skinning selection pipeline layout\n", __FUNCTION__);
    return false;
  }

  /* level */
  std::vector<VkDescriptorSetLayout> levelLayouts = {
    mRenderData.rdAssimpTextureDescriptorLayout,
    mRenderData.rdAssimpLevelDescriptorLayout };

  if (!PipelineLayout::init(mRenderData, mRenderData.rdAssimpLevelPipelineLayout, levelLayouts, pushConstants)) {
    Logger::log(1, "%s error: could not init Assimp Level pipeline layout\n", __FUNCTION__);
    return false;
  }

  /* ground mesh drawing */
  std::vector<VkDescriptorSetLayout> groundMeshLayouts = {
    mRenderData.rdGroundMeshDescriptorLayout };

  if (!PipelineLayout::init(mRenderData, mRenderData.rdGroundMeshPipelineLayout, groundMeshLayouts)) {
    Logger::log(1, "%s error: could not init Assimp ground mesh drawing pipeline layout\n", __FUNCTION__);
    return false;
  }

  /* transform compute */
  std::vector<VkPushConstantRange> computePushConstants = { { VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(VkComputePushConstants) } };

  std::vector<VkDescriptorSetLayout> transformLayouts = {
    mRenderData.rdAssimpComputeTransformDescriptorLayout,
    mRenderData.rdAssimpComputeTransformPerModelDescriptorLayout };

  if (!PipelineLayout::init(mRenderData, mRenderData.rdAssimpComputeTransformaPipelineLayout, transformLayouts, computePushConstants)) {
    Logger::log(1, "%s error: could not init Assimp transform compute pipeline layout\n", __FUNCTION__);
    return false;
  }

  /* matrix mult compute */
  std::vector<VkDescriptorSetLayout> matrixMultLayouts = {
    mRenderData.rdAssimpComputeMatrixMultDescriptorLayout,
    mRenderData.rdAssimpComputeMatrixMultPerModelDescriptorLayout };

  if (!PipelineLayout::init(mRenderData, mRenderData.rdAssimpComputeMatrixMultPipelineLayout, matrixMultLayouts, computePushConstants)) {
    Logger::log(1, "%s error: could not init Assimp matrix multiplication compute pipeline layout\n", __FUNCTION__);
    return false;
  }

  /* line drawing */
  std::vector<VkDescriptorSetLayout> lineLayouts = {
    mRenderData.rdLineDescriptorLayout };

  if (!PipelineLayout::init(mRenderData, mRenderData.rdLinePipelineLayout, lineLayouts)) {
    Logger::log(1, "%s error: could not init Assimp line drawing pipeline layout\n", __FUNCTION__);
    return false;
  }

  /* skybox */
  std::vector<VkDescriptorSetLayout> skyboxLayouts = {
    mRenderData.rdAssimpTextureDescriptorLayout,
    mRenderData.rdSkyboxDescriptorLayout };

  if (!PipelineLayout::init(mRenderData, mRenderData.rdSkyboxPipelineLayout, skyboxLayouts)) {
    Logger::log(1, "%s error: could not init Assimp skybox pipeline layout\n", __FUNCTION__);
    return false;
  }

  return true;
}

bool VkRenderer::createPipelines() {
  std::string vertexShaderFile = "shader/assimp.vert.spv";
  std::string fragmentShaderFile = "shader/assimp.frag.spv";
  if (!SkinningPipeline::init(mRenderData, mRenderData.rdAssimpPipelineLayout,
      mRenderData.rdAssimpPipeline, mRenderData.rdRenderpass, 2, vertexShaderFile, fragmentShaderFile)) {
    Logger::log(1, "%s error: could not init Assimp shader pipeline\n", __FUNCTION__);
    return false;
  }

  vertexShaderFile = "shader/assimp_skinning.vert.spv";
  fragmentShaderFile = "shader/assimp_skinning.frag.spv";
  if (!SkinningPipeline::init(mRenderData, mRenderData.rdAssimpSkinningPipelineLayout,
      mRenderData.rdAssimpSkinningPipeline, mRenderData.rdRenderpass, 2, vertexShaderFile, fragmentShaderFile)) {
    Logger::log(1, "%s error: could not init Assimp Skinning shader pipeline\n", __FUNCTION__);
    return false;
  }

  vertexShaderFile = "shader/assimp_selection.vert.spv";
  fragmentShaderFile = "shader/assimp_selection.frag.spv";
  if (!SkinningPipeline::init(mRenderData, mRenderData.rdAssimpSelectionPipelineLayout,
      mRenderData.rdAssimpSelectionPipeline, mRenderData.rdSelectionRenderpass, 3,
      vertexShaderFile, fragmentShaderFile)) {
    Logger::log(1, "%s error: could not init Assimp Selection shader pipeline\n", __FUNCTION__);
    return false;
  }

  vertexShaderFile = "shader/assimp_skinning_selection.vert.spv";
  fragmentShaderFile = "shader/assimp_skinning_selection.frag.spv";
  if (!SkinningPipeline::init(mRenderData, mRenderData.rdAssimpSkinningSelectionPipelineLayout,
      mRenderData.rdAssimpSkinningSelectionPipeline, mRenderData.rdSelectionRenderpass, 3,
      vertexShaderFile, fragmentShaderFile)) {
    Logger::log(1, "%s error: could not init Assimp Skinning Selection shader pipeline\n", __FUNCTION__);
    return false;
  }

  vertexShaderFile = "shader/assimp_skinning_morph.vert.spv";
  fragmentShaderFile = "shader/assimp_skinning_morph.frag.spv";
  if (!SkinningPipeline::init(mRenderData, mRenderData.rdAssimpSkinningMorphPipelineLayout,
      mRenderData.rdAssimpSkinningMorphPipeline, mRenderData.rdRenderpass, 2, vertexShaderFile, fragmentShaderFile)) {
    Logger::log(1, "%s error: could not init Assimp Morph Anim Skinning shader pipeline\n", __FUNCTION__);
    return false;
  }

  vertexShaderFile = "shader/assimp_skinning_morph_selection.vert.spv";
  fragmentShaderFile = "shader/assimp_skinning_morph_selection.frag.spv";
  if (!SkinningPipeline::init(mRenderData, mRenderData.rdAssimpSkinningMorphSelectionPipelineLayout,
      mRenderData.rdAssimpSkinningMorphSelectionPipeline, mRenderData.rdSelectionRenderpass, 3,
      vertexShaderFile, fragmentShaderFile)) {
    Logger::log(1, "%s error: could not init Assimp Morph Anim Skinning Selection shader pipeline\n", __FUNCTION__);
    return false;
  }

  vertexShaderFile = "shader/assimp_level.vert.spv";
  fragmentShaderFile = "shader/assimp_level.frag.spv";
  if (!SkinningPipeline::init(mRenderData, mRenderData.rdAssimpLevelPipelineLayout,
      mRenderData.rdAssimpLevelPipeline, mRenderData.rdLevelRenderpass, 2, vertexShaderFile, fragmentShaderFile)) {
    Logger::log(1, "%s error: could not init Assimp Level shader pipeline\n", __FUNCTION__);
    return false;
  }

  vertexShaderFile = "shader/assimp_groundmesh.vert.spv";
  fragmentShaderFile = "shader/assimp_groundmesh.frag.spv";
  if (!GroundMeshPipeline::init(mRenderData, mRenderData.rdLinePipelineLayout,
      mRenderData.rdGroundMeshPipeline, mRenderData.rdLineRenderpass,
      vertexShaderFile, fragmentShaderFile)) {
    Logger::log(1, "%s error: could not init Assimp Ground Mesh drawing shader pipeline\n", __FUNCTION__);
    return false;
  }

  std::string computeShaderFile = "shader/assimp_instance_transform.comp.spv";
  if (!ComputePipeline::init(mRenderData, mRenderData.rdAssimpComputeTransformaPipelineLayout,
      mRenderData.rdAssimpComputeTransformPipeline, computeShaderFile)) {
    Logger::log(1, "%s error: could not init Assimp Transform compute shader pipeline\n", __FUNCTION__);
    return false;
  }

  computeShaderFile = "shader/assimp_instance_matrix_mult.comp.spv";
  if (!ComputePipeline::init(mRenderData, mRenderData.rdAssimpComputeMatrixMultPipelineLayout,
      mRenderData.rdAssimpComputeMatrixMultPipeline, computeShaderFile)) {
    Logger::log(1, "%s error: could not init Assimp Matrix Mult compute shader pipeline\n", __FUNCTION__);
    return false;
  }

  computeShaderFile = "shader/assimp_instance_headmove_transform.comp.spv";
  if (!ComputePipeline::init(mRenderData, mRenderData.rdAssimpComputeTransformaPipelineLayout,
      mRenderData.rdAssimpComputeHeadMoveTransformPipeline, computeShaderFile)) {
    Logger::log(1, "%s error: could not init Assimp Head Movement Transform compute shader pipeline\n", __FUNCTION__);
    return false;
  }

  vertexShaderFile = "shader/line.vert.spv";
  fragmentShaderFile = "shader/line.frag.spv";
  if (!LinePipeline::init(mRenderData, mRenderData.rdLinePipelineLayout,
      mRenderData.rdLinePipeline, mRenderData.rdLineRenderpass,
      vertexShaderFile, fragmentShaderFile)) {
    Logger::log(1, "%s error: could not init Assimp line drawing shader pipeline\n", __FUNCTION__);
    return false;
  }

#ifdef GAMEENGINE_PHYSX
  if (!LinePipeline::init(mRenderData, mRenderData.rdLinePipelineLayout,
      mRenderData.rdPhysXOverlayPipeline, mRenderData.rdLineRenderpass,
      vertexShaderFile, fragmentShaderFile, false)) {
    Logger::log(1, "%s error: could not init PhysX overlay pipeline\n", __FUNCTION__);
    return false;
  }
  if (!LinePipeline::init(mRenderData, mRenderData.rdLinePipelineLayout,
      mRenderData.rdPhysXContactTrianglePipeline, mRenderData.rdLineRenderpass,
      vertexShaderFile, fragmentShaderFile, true, true)) {
    Logger::log(1, "%s error: could not init PhysX contact triangle pipeline\n", __FUNCTION__);
    return false;
  }
#endif

  if (!initScriptDebugPipelines(vertexShaderFile, fragmentShaderFile) || !mGameUIRenderer.Init(mRenderData)) return false;

  vertexShaderFile = "shader/skybox.vert.spv";
  fragmentShaderFile = "shader/skybox.frag.spv";
  if (!SkyboxPipeline::init(mRenderData, mRenderData.rdSkyboxPipelineLayout,
      mRenderData.rdSkyboxPipeline, mRenderData.rdLevelRenderpass,
      vertexShaderFile, fragmentShaderFile)) {
    Logger::log(1, "%s error: could not init Assimp skybox shader pipeline\n", __FUNCTION__);
    return false;
  }

  return true;
}

bool VkRenderer::createFramebuffer() {
  if (!Framebuffer::init(mRenderData)) {
    Logger::log(1, "%s error: could not init framebuffer\n", __FUNCTION__);
    return false;
  }
  if (!SelectionFramebuffer::init(mRenderData)) {
    Logger::log(1, "%s error: could not init selectonframebuffer\n", __FUNCTION__);
    return false;
  }
  return true;
}

bool VkRenderer::createCommandPools() {
  if (!CommandPool::init(mRenderData, vkb::QueueType::graphics, mRenderData.rdCommandPool)) {
    Logger::log(1, "%s error: could not create graphics command pool\n", __FUNCTION__);
    return false;
  }

  /* use graphics queue if we have a shared queue  */
  vkb::QueueType computeQueue = mHasDedicatedComputeQueue ? vkb::QueueType::compute : vkb::QueueType::graphics;
  if (!CommandPool::init(mRenderData, computeQueue, mRenderData.rdComputeCommandPool)) {
    Logger::log(1, "%s error: could not create compute command pool\n", __FUNCTION__);
    return false;
  }

  return true;
}

bool VkRenderer::createCommandBuffers() {
  if (!CommandBuffer::init(mRenderData,mRenderData.rdCommandPool, mRenderData.rdCommandBuffer)) {
    Logger::log(1, "%s error: could not create command buffers\n", __FUNCTION__);
    return false;
  }

  if (!CommandBuffer::init(mRenderData,mRenderData.rdCommandPool, mRenderData.rdImGuiCommandBuffer)) {
    Logger::log(1, "%s error: could not create ImGui command buffers\n", __FUNCTION__);
    return false;
  }

  if (!CommandBuffer::init(mRenderData,mRenderData.rdCommandPool, mRenderData.rdLineCommandBuffer)) {
    Logger::log(1, "%s error: could not create line drawing command buffers\n", __FUNCTION__);
    return false;
  }

  if (!CommandBuffer::init(mRenderData,mRenderData.rdComputeCommandPool, mRenderData.rdComputeCommandBuffer)) {
    Logger::log(1, "%s error: could not create compute command buffers\n", __FUNCTION__);
    return false;
  }

  return true;
}

bool VkRenderer::createSyncObjects() {
  if (!SyncObjects::init(mRenderData)) {
    Logger::log(1, "%s error: could not create sync objects\n", __FUNCTION__);
    return false;
  }
  return true;
}

bool VkRenderer::initVma() {
  VmaAllocatorCreateInfo allocatorInfo{};
  allocatorInfo.physicalDevice = mRenderData.rdVkbPhysicalDevice.physical_device;
  allocatorInfo.device = mRenderData.rdVkbDevice.device;
  allocatorInfo.instance = mRenderData.rdVkbInstance.instance;

  VkResult result = vmaCreateAllocator(&allocatorInfo, &mRenderData.rdAllocator);
  if (result != VK_SUCCESS) {
    Logger::log(1, "%s error: could not init VMA (error %i)\n", __FUNCTION__, result);
    return false;
  }
  return true;
}

bool VkRenderer::initUserInterface() {
  if (!userInterface.init(mRenderData, mModelInstCamData)) {
    Logger::log(1, "%s error: could not init ImGui\n", __FUNCTION__);
    return false;
  }
  return true;
}

bool VkRenderer::hasModel(std::string modelFileName) {
  auto modelIter =  std::find_if(mModelInstCamData.micModelList.begin(), mModelInstCamData.micModelList.end(),
    [modelFileName](const auto& model) {
      return model->getModelFileNamePath() == modelFileName || model->getModelFileName() == modelFileName;
    });
  return modelIter != mModelInstCamData.micModelList.end();
}

std::shared_ptr<AssimpModel> VkRenderer::getModel(std::string modelFileName) {
  auto modelIter =  std::find_if(mModelInstCamData.micModelList.begin(), mModelInstCamData.micModelList.end(),
    [modelFileName](const auto& model) {
      return model->getModelFileNamePath() == modelFileName || model->getModelFileName() == modelFileName;
    });
  if (modelIter != mModelInstCamData.micModelList.end()) {
    return *modelIter;
  }
  return nullptr;
}

bool VkRenderer::addModel(std::string modelFileName, bool addInitialInstance, bool withUndo) {
  if (hasModel(modelFileName)) {
    Logger::log(1, "%s warning: model '%s' already existed, skipping\n", __FUNCTION__, modelFileName.c_str());
    return false;
  }

  std::shared_ptr<AssimpModel> model = std::make_shared<AssimpModel>();
  if (!model->loadModel(mRenderData, modelFileName)) {
    Logger::log(1, "%s error: could not load model file '%s'\n", __FUNCTION__, modelFileName.c_str());
    return false;
  }

  mModelInstCamData.micModelList.emplace_back(model);

  int prevSelectedModelId = mModelInstCamData.micSelectedModel;
  int prevSelectedInstanceId = mModelInstCamData.micSelectedInstance;

  std::shared_ptr<AssimpInstance> firstInstance;
  if (addInitialInstance) {
    /* also add a new instance here to see the model, but skip undo recording the new instance */
    firstInstance = addInstance(model, false);
    if (!firstInstance) {
      Logger::log(1, "%s error: could not add initial instance for model '%s'\n", __FUNCTION__, modelFileName.c_str());
      return false;
    }

    gameObjectHierarchy.addGameObject({model->getModelFileName(), 0, FileType::MODEL, firstInstance});

    /* center the first real model instance */
    if (mModelInstCamData.micAssimpInstances.size() == 2) {
      centerInstance(firstInstance);
    }
  }

  /* select new model and new instance */
  mModelInstCamData.micSelectedModel = mModelInstCamData.micModelList.size() - 1;
  mModelInstCamData.micSelectedInstance = mModelInstCamData.micAssimpInstances.size() - 1;

  if (withUndo) {
    mModelInstCamData.micSettingsContainer->applyLoadModel(model, mModelInstCamData.micSelectedModel, firstInstance,
      mModelInstCamData.micSelectedModel, prevSelectedModelId,
      mModelInstCamData.micSelectedInstance, prevSelectedInstanceId);
  }

  return true;
}

void VkRenderer::addExistingModel(std::shared_ptr<AssimpModel> model, int indexPos) {
  Logger::log(2, "%s: inserting model %s on pos %i\n", __FUNCTION__, model->getModelFileName().c_str(), indexPos);
  mModelInstCamData.micPendingDeleteAssimpModels.erase(model);
  mModelInstCamData.micModelList.insert(mModelInstCamData.micModelList.begin() + indexPos, model);
}

void VkRenderer::deleteModel(std::string modelFileName, bool withUndo) {
  auto& models = mModelInstCamData.micModelList;
  const auto model = getModel(modelFileName);
  const auto modelIndex = std::find(models.begin(), models.end(), model);
  if (!model || modelIndex == models.end() || modelIndex == models.begin()) return;

  const auto indexPos = static_cast<int>(modelIndex - models.begin());
  const int prevSelectedModelId = mModelInstCamData.micSelectedModel;
  const int prevSelectedInstanceId = mModelInstCamData.micSelectedInstance;
  auto& instances = mModelInstCamData.micAssimpInstances;
  const auto selectedInstance = prevSelectedInstanceId > 0 && static_cast<size_t>(prevSelectedInstanceId) < instances.size()
    ? instances[prevSelectedInstanceId] : nullptr;

  std::vector<std::shared_ptr<AssimpInstance>> deletedInstances;
  const auto belongsToModel = [&model](const auto& instance) { return instance && instance->getModel() == model; };
  std::copy_if(instances.begin(), instances.end(), std::back_inserter(deletedInstances), belongsToModel);
  for (const auto& instance : deletedInstances) {
    inspectorWindow.cancelScriptAttachment(instance->id);
    mScriptRuntime.Remove(instance.get());
  }
  std::erase_if(instances, belongsToModel);

  auto& instancesPerModel = mModelInstCamData.micAssimpInstancesPerModel;
  if (const auto group = instancesPerModel.find(model->getModelFileName()); group != instancesPerModel.end()) {
    std::erase_if(group->second, belongsToModel);
    if (group->second.empty()) instancesPerModel.erase(group);
  }
  if (model->getTriangleCount() > 0) {
    mModelInstCamData.micPendingDeleteAssimpModels.insert(model);
  }
  models.erase(modelIndex);
  gameObjectHierarchy.removeModelObjects(model);

  if (prevSelectedModelId >= indexPos) {
    mModelInstCamData.micSelectedModel = std::max(models.size() > 1 ? 1 : 0, prevSelectedModelId - 1);
  }
  const auto selected = std::find(instances.begin(), instances.end(), selectedInstance);
  mModelInstCamData.micSelectedInstance = selected == instances.end() ? 0 : static_cast<int>(selected - instances.begin());
  if (mModelInstCamData.micSelectedInstance == 0) {
    mRenderData.rdHighlightSelectedInstance = false;
  }

  if (withUndo) {
    mModelInstCamData.micSettingsContainer->applyDeleteModel(model, indexPos, deletedInstances,
      mModelInstCamData.micSelectedModel, prevSelectedModelId,
      mModelInstCamData.micSelectedInstance, prevSelectedInstanceId);
  }

  assignInstanceIndices();
  updateTriangleCount();
}

std::shared_ptr<AssimpInstance> VkRenderer::getInstanceById(int instanceId) {
  if (instanceId < mModelInstCamData.micAssimpInstances.size()) {
    return mModelInstCamData.micAssimpInstances.at(instanceId);
  } else {
    Logger::log(1, "%s error: instance id %i out of range, we only have %i instances\n", __FUNCTION__, instanceId,  mModelInstCamData.micAssimpInstances.size());
    return mModelInstCamData.micAssimpInstances.at(0);
  }
}

std::shared_ptr<AssimpInstance> VkRenderer::addInstance(std::shared_ptr<AssimpModel> model, bool withUndo, std::string_view sceneObjectId) {
  if (!model) return {};
  auto newInstance = std::make_shared<AssimpInstance>(model);
  if (!newInstance->initializeSceneObjectId(sceneObjectId.empty() ? scene_object_ids::New() : std::string(sceneObjectId))) return {};
  mModelInstCamData.micAssimpInstances.emplace_back(newInstance);
  mModelInstCamData.micAssimpInstancesPerModel[model->getModelFileName()].emplace_back(newInstance);

  int prevSelectedInstanceId = mModelInstCamData.micSelectedInstance;

  /* select new instance */
  mModelInstCamData.micSelectedInstance = mModelInstCamData.micAssimpInstances.size() - 1;
  if (withUndo) {
    mModelInstCamData.micSettingsContainer->applyNewInstance(newInstance,
      mModelInstCamData.micSelectedInstance, prevSelectedInstanceId);
  }

  assignInstanceIndices();
  updateTriangleCount();

  return newInstance;
}

void VkRenderer::addExistingInstance(std::shared_ptr<AssimpInstance> instance, int indexPos, int indexPerModelPos) {
  Logger::log(2, "%s: inserting instance on pos %i\n", __FUNCTION__, indexPos);
  mModelInstCamData.micAssimpInstances.insert(mModelInstCamData.micAssimpInstances.begin() + indexPos, instance);
  mModelInstCamData.micAssimpInstancesPerModel[instance->getModel()->getModelFileName()].insert(
    mModelInstCamData.micAssimpInstancesPerModel[instance->getModel()->getModelFileName()].begin() +
    indexPerModelPos, instance);

  assignInstanceIndices();
  updateTriangleCount();
}

void VkRenderer::addInstances(std::shared_ptr<AssimpModel> model, int numInstances) {
  size_t animClipNum = model->getAnimClips().size();
  std::vector<std::shared_ptr<AssimpInstance>> newInstances;
  for (int i = 0; i < numInstances; ++i) {
    int xPos = std::rand() % 250 - 125;
    int zPos = std::rand() % 250 - 125;
    int rotation = std::rand() % 360 - 180;
    int clipNr = animClipNum > 0 ? static_cast<int>(std::rand() % animClipNum) : 0;
    float animSpeed = (std::rand() % 50 + 75) / 100.0f;

    std::shared_ptr<AssimpInstance> newInstance = std::make_shared<AssimpInstance>(model, glm::vec3(xPos, 0.0f, zPos), glm::vec3(0.0f, rotation, 0.0f));
    newInstance->initializeSceneObjectId(scene_object_ids::New());
    if (animClipNum > 0) {
      InstanceSettings instSettings = newInstance->getInstanceSettings();
      instSettings.isFirstAnimClipNr = clipNr;
      instSettings.isSecondAnimClipNr = clipNr;
      instSettings.isAnimSpeedFactor = animSpeed;
      instSettings.isAnimBlendFactor = 0.0f;
      newInstance->setInstanceSettings(instSettings);
    }
    newInstances.emplace_back(newInstance);
    mModelInstCamData.micAssimpInstances.emplace_back(newInstance);
    mModelInstCamData.micAssimpInstancesPerModel[model->getModelFileName()].emplace_back(newInstance);
  }

  int prevSelectedInstanceId = mModelInstCamData.micSelectedInstance;

  /* select new instance */
  mModelInstCamData.micSelectedInstance = mModelInstCamData.micAssimpInstances.size() - 1;
  mModelInstCamData.micSettingsContainer->applyNewMultiInstance(newInstances, mModelInstCamData.micSelectedInstance, prevSelectedInstanceId);

  assignInstanceIndices();
  updateTriangleCount();
}

void VkRenderer::deleteInstance(std::shared_ptr<AssimpInstance> instance, bool withUndo) {
  if (withUndo) finishEditorPoseEdit();
  inspectorWindow.cancelScriptAttachment(instance->id);
  mScriptRuntime.Remove(instance.get());
  gameObjectHierarchy.retainRemovedInstance(instance);
  std::shared_ptr<AssimpModel> currentModel = instance->getModel();
  std::string currentModelName = currentModel->getModelFileName();

  mModelInstCamData.micAssimpInstances.erase(
    std::remove_if(
      mModelInstCamData.micAssimpInstances.begin(),
      mModelInstCamData.micAssimpInstances.end(),
      [instance](std::shared_ptr<AssimpInstance> inst) { return inst == instance; }),
      mModelInstCamData.micAssimpInstances.end());

  mModelInstCamData.micAssimpInstancesPerModel[currentModelName].erase(
    std::remove_if(
      mModelInstCamData.micAssimpInstancesPerModel[currentModelName].begin(),
      mModelInstCamData.micAssimpInstancesPerModel[currentModelName].end(),
      [instance](std::shared_ptr<AssimpInstance> inst) { return inst == instance; }),
      mModelInstCamData.micAssimpInstancesPerModel[currentModelName].end());

  int prevSelectedInstanceId = mModelInstCamData.micSelectedInstance;

  /* reset to previous instance */
  if (mModelInstCamData.micSelectedInstance > 0) {
    mModelInstCamData.micSelectedInstance -= 1;
  }

  if (withUndo) {
    mModelInstCamData.micSettingsContainer->applyDeleteInstance(instance, mModelInstCamData.micSelectedInstance, prevSelectedInstanceId);
  }

  assignInstanceIndices();
  updateTriangleCount();
}

void VkRenderer::cloneInstance(std::shared_ptr<AssimpInstance> instance) {
  std::shared_ptr<AssimpModel> currentModel = instance->getModel();
  std::shared_ptr<AssimpInstance> newInstance = std::make_shared<AssimpInstance>(currentModel);
  newInstance->initializeSceneObjectId(scene_object_ids::New());
  InstanceSettings newInstanceSettings = instance->getInstanceSettings();

  newInstanceSettings.isSceneParentId.clear();
  if (newInstanceSettings.isPrefabLink && newInstanceSettings.isPrefabLink->IsTree()) newInstanceSettings.isPrefabLink.reset();
  /* slight offset to see new instance */
  newInstanceSettings.isWorldPosition += glm::vec3(1.0f, 0.0f, -1.0f);
  newInstance->setInstanceSettings(newInstanceSettings);

  mModelInstCamData.micAssimpInstances.emplace_back(newInstance);
  mModelInstCamData.micAssimpInstancesPerModel[currentModel->getModelFileName()].emplace_back(newInstance);

  int prevSelectedInstanceId = mModelInstCamData.micSelectedInstance;

  /* select new instance */
  mModelInstCamData.micSelectedInstance = mModelInstCamData.micAssimpInstances.size() - 1;
  mModelInstCamData.micSettingsContainer->applyNewInstance(newInstance, mModelInstCamData.micSelectedInstance, prevSelectedInstanceId);

  assignInstanceIndices();

  /* add behavior tree after new id was set */
  newInstanceSettings = newInstance->getInstanceSettings();
  if (!newInstanceSettings.isNodeTreeName.empty()) {
    addBehavior(newInstance, mModelInstCamData.micBehaviorData.at(newInstanceSettings.isNodeTreeName));
  }

  updateTriangleCount();
}

/* keep scaling and axis flipping */
void VkRenderer::cloneInstances(std::shared_ptr<AssimpInstance> instance, int numClones) {
  std::shared_ptr<AssimpModel> model = instance->getModel();
  std::vector<std::shared_ptr<AssimpInstance>> newInstances;
  for (int i = 0; i < numClones; ++i) {
    int xPos = std::rand() % 250 - 125;
    int zPos = std::rand() % 250 - 125;
    int rotation = std::rand() % 360 - 180;

    std::shared_ptr<AssimpInstance> newInstance = std::make_shared<AssimpInstance>(model);
    newInstance->initializeSceneObjectId(scene_object_ids::New());
    InstanceSettings instSettings = instance->getInstanceSettings();
    instSettings.isSceneParentId.clear();
    if (instSettings.isPrefabLink && instSettings.isPrefabLink->IsTree()) instSettings.isPrefabLink.reset();
    instSettings.isWorldPosition = glm::vec3(xPos, instSettings.isWorldPosition.y, zPos);
    instSettings.isWorldRotation = glm::vec3(0.0f, rotation, 0.0f);

    newInstance->setInstanceSettings(instSettings);

    newInstances.emplace_back(newInstance);
    mModelInstCamData.micAssimpInstances.emplace_back(newInstance);
    mModelInstCamData.micAssimpInstancesPerModel[model->getModelFileName()].emplace_back(newInstance);
  }

  assignInstanceIndices();

  /* add behavior tree after new id was set */
  for (int i = 0; i < numClones; ++i) {
    InstanceSettings newInstanceSettings = newInstances.at(i)->getInstanceSettings();
    if (!newInstanceSettings.isNodeTreeName.empty()) {
      addBehavior(newInstances.at(i), mModelInstCamData.micBehaviorData.at(newInstanceSettings.isNodeTreeName));
    }
  }

  int prevSelectedInstanceId = mModelInstCamData.micSelectedInstance;

  /* select new instance */
  mModelInstCamData.micSelectedInstance = mModelInstCamData.micAssimpInstances.size() - 1;
  mModelInstCamData.micSettingsContainer->applyNewMultiInstance(newInstances, mModelInstCamData.micSelectedInstance, prevSelectedInstanceId);

  updateTriangleCount();
}

void VkRenderer::centerInstance(std::shared_ptr<AssimpInstance> instance) {
  InstanceSettings instSettings = instance->getInstanceSettings();
  mModelInstCamData.micCameras.at(mModelInstCamData.micSelectedCamera)->moveCameraTo(instSettings.isWorldPosition + glm::vec3(5.0f));
}

std::vector<glm::vec3> VkRenderer::getPositionOfAllInstances() {
  std::vector<glm::vec3> positions;

  /* skip null instance */
  for (int i = 1; i < mModelInstCamData.micAssimpInstances.size(); ++i) {
    glm::vec3 modelPos = mModelInstCamData.micAssimpInstances.at(i)->getWorldPosition();
    positions.emplace_back(modelPos);
  }

  return positions;
}

void VkRenderer::editGraph(std::string graphName) {
  if (mModelInstCamData.micBehaviorData.count(graphName) > 0) {
    mGraphEditor->loadData(mModelInstCamData.micBehaviorData.at(graphName)->getBehaviorData());
  } else {
    Logger::log(1, "%s error: graph '%s' not found\n", __FUNCTION__, graphName.c_str());
  }
}

std::shared_ptr<SingleInstanceBehavior> VkRenderer::createEmptyGraph() {
  mGraphEditor->createEmptyGraph();
  return mGraphEditor->getData();
}

void VkRenderer::initOctree(int thresholdPerBox, int maxDepth) {
  mOctree = std::make_shared<Octree>(mWorldBoundaries, thresholdPerBox, maxDepth);

  /* octree needs to get bounding box of the instances */
  mOctree->mInstanceGetBoundingBoxCallbackFunction = [this](int instanceId) {
    return mModelInstCamData.micAssimpInstances.at(instanceId)->getBoundingBox();
  };
}

std::shared_ptr<BoundingBox3D> VkRenderer::getWorldBoundaries() {
  return mWorldBoundaries;
}

void VkRenderer::initTriangleOctree(int thresholdPerBox, int maxDepth) {
  mTriangleOctree = std::make_shared<TriangleOctree>(mWorldBoundaries, thresholdPerBox, maxDepth);
}

void VkRenderer::addBehavior(std::shared_ptr<AssimpInstance> instance, std::shared_ptr<SingleInstanceBehavior> behavior) {

  mBehviorTimer.start();
  mBehaviorManager->addInstance(instance, behavior);
  mRenderData.rdBehaviorTime += mBehviorTimer.stop();
  Logger::log(1, "%s: added behavior %s to instance %i\n", __FUNCTION__, behavior->getBehaviorData()->bdName.c_str(), instance->getInstanceIndexPosition());
}

void VkRenderer::delBehavior(std::shared_ptr<AssimpInstance> instance) {
  mBehviorTimer.start();
  mBehaviorManager->removeInstance(instance);
  mRenderData.rdBehaviorTime += mBehviorTimer.stop();

  Logger::log(1, "%s: removed behavior from instance %i\n", __FUNCTION__, instance->getInstanceIndexPosition());
}

void VkRenderer::addModelBehavior(std::string modelName, std::shared_ptr<SingleInstanceBehavior> behavior) {
  std::shared_ptr<AssimpModel> model = getModel(modelName);
  if (!model) {
    Logger::log(1, "%s error: model %s not found\n", __FUNCTION__, modelName.c_str());
    return;
  }

  for (auto& instance : mModelInstCamData.micAssimpInstancesPerModel[modelName]) {
    InstanceSettings settings = instance->getInstanceSettings();
    mBehaviorManager->addInstance(instance, behavior);
    settings.isNodeTreeName = behavior->getBehaviorData()->bdName;
    instance->setInstanceSettings(settings);
  }

  Logger::log(1, "%s: added behavior %s to all instances of model %s\n", __FUNCTION__, behavior->getBehaviorData()->bdName.c_str(), modelName.c_str());
}

void VkRenderer::delModelBehavior(std::string modelName) {
  std::shared_ptr<AssimpModel> model = getModel(modelName);
  if (!model) {
    Logger::log(1, "%s error: model %s not found\n", __FUNCTION__, modelName.c_str());
    return;
  }

  for (auto& instance : mModelInstCamData.micAssimpInstancesPerModel[modelName]) {
    InstanceSettings settings = instance->getInstanceSettings();
    mBehaviorManager->removeInstance(instance);
    settings.isNodeTreeName.clear();
    instance->setInstanceSettings(settings);

    /* works here because we don't edit instances */
    instance->stopInstance();
  }

  Logger::log(1, "%s: removed behavior from all instances of model %s\n", __FUNCTION__, modelName.c_str());
}

void VkRenderer::updateInstanceSettings(std::shared_ptr<AssimpInstance> instance, graphNodeType nodeType,
    instanceUpdateType updateType, nodeCallbackVariant data, bool extraSetting) {
  InstanceSettings settings = instance->getInstanceSettings();
  moveDirection dir = settings.isMoveDirection;
  moveState state = settings.isMoveState;

  switch (nodeType) {
    case graphNodeType::instanceMovement:
      if (instance->scriptParented || instance->scriptKinematicPose || instance->scriptNavigationOwned) break;
      switch (updateType) {
        case instanceUpdateType::moveDirection:
          dir = std::get<moveDirection>(data);
          instance->updateInstanceState(state, dir);
          break;
        case instanceUpdateType::moveState:
          state = std::get<moveState>(data);
          instance->updateInstanceState(state, dir);
          break;
        case instanceUpdateType::speed:
          instance->setForwardSpeed(std::get<float>(data));
          break;
        case instanceUpdateType::rotation:
          if (instance->scriptPhysicsRotation) break;
          /* true if relative rotation */
          if (extraSetting) {
            instance->rotateInstance(std::get<float>(data));
          } else {
            glm::vec3 currentRotation = instance->getRotation();
            instance->setRotation(glm::vec3(currentRotation.x, std::get<float>(data), currentRotation.z));
          }
          break;
        case instanceUpdateType::position:
          instance->setWorldPosition(std::get<glm::vec3>(data));
          break;
        default:
          /* do nothing */
          break;
      }
      break;
    case graphNodeType::action:
      if (updateType == instanceUpdateType::moveState) {
        state = std::get<moveState>(data);
        instance->setNextInstanceState(state);
      }
      break;
    case graphNodeType::faceAnim:
      switch (updateType) {
        case instanceUpdateType::faceAnimIndex:
          instance->setFaceAnim(std::get<faceAnimation>(data));
          break;
        case instanceUpdateType::faceAnimWeight:
          instance->setFaceAnimWeight(std::get<float>(data));
          break;
        default:
          /* do nothing */
          break;
      }
      break;
    case graphNodeType::headAmin:
      switch (updateType) {
        case instanceUpdateType::headAnim:
          instance->setHeadAnim(std::get<glm::vec2>(data));
          break;
        default:
          /* do nothing */
          break;
      }
      break;
    case graphNodeType::randomNavigation:
      if (instance->scriptParented || instance->scriptKinematicPose || instance->scriptNavigationOwned || instance->scriptPhysicsRotation) break;
      {
        std::vector<int> allNavTargets = getNavTargets();

        /* use a random target as an example */
        if (!allNavTargets.empty() && settings.isPathTargetInstance == -1) {
          std::shuffle(allNavTargets.begin(), allNavTargets.end(), mRandomEngine);
          instance->setPathTargetInstanceId(allNavTargets.at(0));
          instance->setNavigationEnabled(true);
        }
      }
      break;
    default:
      /* do nothing */
      break;
  }
}

void VkRenderer::addBehaviorEvent(std::shared_ptr<AssimpInstance> instance, nodeEvent event) {
  InstanceSettings instSettings = instance->getInstanceSettings();
  /* add event only if instance has a node tree template to react */
  if (!instSettings.isNodeTreeName.empty()) {
    activeBehaviors().addEvent(instance, event);
  }
}

void VkRenderer::postDelNodeTree(std::string nodeTreeName) {
  for (auto& instance : mModelInstCamData.micAssimpInstances) {
    InstanceSettings settings = instance->getInstanceSettings();
    if (settings.isNodeTreeName == nodeTreeName) {
      mBehaviorManager->removeInstance(instance);
      settings.isNodeTreeName.clear();
    }
    instance->setInstanceSettings(settings);

    instance->stopInstance();
  }

  if (mGraphEditor->getCurrentEditedTreeName() == nodeTreeName) {
    mGraphEditor->closeEditor();
  }
}

bool VkRenderer::hasLevel(std::string levelFileName) {
  auto levelIter =  std::find_if(mModelInstCamData.micLevels.begin(), mModelInstCamData.micLevels.end(),
    [levelFileName](const auto& level) {
      return level->getLevelFileNamePath() == levelFileName || level->getLevelFileName() == levelFileName;
    });
  return levelIter != mModelInstCamData.micLevels.end();
}

std::shared_ptr<AssimpLevel> VkRenderer::getLevel(std::string levelFileName) {
  auto levelIter =  std::find_if(mModelInstCamData.micLevels.begin(), mModelInstCamData.micLevels.end(),
    [levelFileName](const auto& level) {
      return level->getLevelFileNamePath() == levelFileName || level->getLevelFileName() == levelFileName;
    });
  if (levelIter != mModelInstCamData.micLevels.end()) {
    return *levelIter;
  }
  return nullptr;
}

bool VkRenderer::addLevel(std::string levelFileName, bool updateVertexData) {
  if (hasLevel(levelFileName)) {
    Logger::log(1, "%s warning: level '%s' already existed, skipping\n", __FUNCTION__, levelFileName.c_str());
    return false;
  }

  std::shared_ptr<AssimpLevel> level = std::make_shared<AssimpLevel>();
  if (!level->loadLevel(mRenderData, levelFileName)) {
    level->cleanup(mRenderData);
    Logger::log(1, "%s error: could not load level file '%s'\n", __FUNCTION__, levelFileName.c_str());
    return false;
  }

  mModelInstCamData.micLevels.emplace_back(level);

  /* select new level */
  mModelInstCamData.micSelectedLevel = mModelInstCamData.micLevels.size() - 1;

  /* update vertex data */
  if (updateVertexData) {
    generateLevelVertexData();
  }

  return true;

}

void VkRenderer::deleteLevel(std::string levelFileName) {
  std::shared_ptr<AssimpLevel> level = getLevel(levelFileName);

  /* save level in separate pending deletion list before purging from model list */
  if (level && (level->getTriangleCount() > 0)) {
    Logger::log(1, "%s: -- adding level %s to pending\n", __FUNCTION__, level->getLevelFileName().c_str());
    mModelInstCamData.micPendingDeleteAssimpLevels.insert(level);
  }

  mModelInstCamData.micLevels.erase(
    std::remove_if(
      mModelInstCamData.micLevels.begin(),
      mModelInstCamData.micLevels.end(),
      [levelFileName](std::shared_ptr<AssimpLevel> level) {
        return level->getLevelFileName() == levelFileName;
      }
    )
  );

  /* decrement selected model index to point to model that is in list before the deleted one */
  if (mModelInstCamData.micSelectedLevel > 1) {
    mModelInstCamData.micSelectedLevel -= 1;
  }

  /* reload default level configuration if only default level is left */
  if (mModelInstCamData.micLevels.size() == 1) {
    resetLevelData();
  }

  generateLevelVertexData();
  updateLevelTriangleCount();
}

void VkRenderer::addNullLevel() {
  std::shared_ptr<AssimpLevel> nullLevel = std::make_shared<AssimpLevel>();
  mModelInstCamData.micLevels.emplace_back(nullLevel);

  mAllLevelAABB.clear();
}

void VkRenderer::generateLevelVertexData() {
  generateLevelAABB();
  generateLevelPhysicsAndNavigation();
  generateLevelWireframe();
  generateGroundTriangleData();

  updateLevelTriangleCount();
}

void VkRenderer::generateGroundTriangleData() {
  mPathFinder.generateGroundTriangles(mRenderData, mTriangleOctree, *getWorldBoundaries());

  std::shared_ptr<VkLineMesh> groundMesh = mPathFinder.getGroundLevelMesh();
  mGroundMeshVertexCount = groundMesh->vertices.size();

  mUploadToVBOTimer.start();
  VertexBuffer::uploadData(mRenderData, mGroundMeshVertexBuffer, *groundMesh);
  mRenderData.rdUploadToVBOTime += mUploadToVBOTimer.stop();
}

void VkRenderer::generateLevelAABB() {
  if (mModelInstCamData.micLevels.size() == 1) {
    return;
  }

  mAllLevelAABB.clear();

  for (const auto& level : mModelInstCamData.micLevels) {
    if (level->getTriangleCount() == 0) {
      continue;
    }

    level->generateAABB();
    mAllLevelAABB.addPoint(level->getAABB().getMinPos());
    mAllLevelAABB.addPoint(level->getAABB().getMaxPos());
  }

  /* update Octree too */
  mWorldBoundaries = std::make_shared<BoundingBox3D>(mAllLevelAABB.getMinPos(), mAllLevelAABB.getMaxPos() - mAllLevelAABB.getMinPos());
  mRenderData.rdWorldStartPos = mWorldBoundaries->getFrontTopLeft();
  mRenderData.rdWorldSize = mWorldBoundaries->getSize();
  initOctree(mRenderData.rdOctreeThreshold, mRenderData.rdOctreeMaxDepth);
  initTriangleOctree(mRenderData.rdLevelOctreeThreshold, mRenderData.rdLevelOctreeMaxDepth);
}

void VkRenderer::generateLevelPhysicsAndNavigation() {
  mTriangleOctree->clear();
  std::vector<navigation::GroundNavigation::Face> scriptFaces;
  mAudioFaceMaterials.clear();
#ifdef GAMEENGINE_PHYSX
  std::vector<glm::vec3> physicsVertices;
  std::vector<std::uint32_t> physicsIndices;
#endif

  int index = 0;
  for (const auto& level : mModelInstCamData.micLevels) {
    if (level->getTriangleCount() == 0) {
      continue;
    }
    Logger::log(1, "%s: generating PhysX and navigation data for level '%s'\n", __FUNCTION__, level->getLevelFileName().c_str());
    const auto& levelMeshes = level->getLevelMeshes();
    glm::mat4 transformMat = level->getWorldTransformMatrix();
    glm::mat3 normalMat = level->getNormalTransformMatrix();

    for (std::size_t meshIndex = 0; meshIndex < levelMeshes.size(); ++meshIndex) {
      const auto& mesh = levelMeshes[meshIndex];
      const bool mirrored = glm::determinant(glm::mat3(transformMat)) < 0.0f;
#ifdef GAMEENGINE_PHYSX
      const auto firstVertex = static_cast<std::uint32_t>(physicsVertices.size());
      for (const auto& vertex : mesh.vertices) {
        physicsVertices.emplace_back(transformMat * glm::vec4(glm::vec3(vertex.position), 1.0f));
      }
      for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        physicsIndices.push_back(firstVertex + mesh.indices[i]);
        physicsIndices.push_back(firstVertex + mesh.indices[i + (mirrored ? 2 : 1)]);
        physicsIndices.push_back(firstVertex + mesh.indices[i + (mirrored ? 1 : 2)]);
      }
      if (mesh.indices.size() >= 3) mAudioFaceMaterials.push_back({physicsIndices.size() / 3, level, level->getMeshMaterial(meshIndex)});
#endif
      for (int i = 0; i < mesh.indices.size(); i += 3) {
        MeshTriangle tri{};
        /* fix w component of position */
        tri.points.at(0) = transformMat * glm::vec4(glm::vec3(mesh.vertices.at(mesh.indices.at(i)).position), 1.0f);
        tri.points.at(1) = transformMat * glm::vec4(glm::vec3(mesh.vertices.at(mesh.indices.at(i + 1)).position), 1.0f);
        tri.points.at(2) = transformMat * glm::vec4(glm::vec3(mesh.vertices.at(mesh.indices.at(i + 2)).position), 1.0f);

        /* precalculate edges */
        tri.edges.at(0) = tri.points.at(1) - tri.points.at(0);
        tri.edges.at(1) = tri.points.at(2) - tri.points.at(1);
        tri.edges.at(2) = tri.points.at(0) - tri.points.at(2);

        tri.edgeLengths.at(0) = glm::length(tri.edges.at(0));
        tri.edgeLengths.at(1) = glm::length(tri.edges.at(1));
        tri.edgeLengths.at(2) = glm::length(tri.edges.at(2));

        AABB triangleAABB;
        triangleAABB.clear();
        triangleAABB.addPoint(tri.points.at(0));
        triangleAABB.addPoint(tri.points.at(1));
        triangleAABB.addPoint(tri.points.at(2));

        /* add a (very) small offset to the size since complete planar triangles may be ignored */
        tri.boundingBox = BoundingBox3D(triangleAABB.getMinPos() - glm::vec3(0.0001f),
                                        triangleAABB.getMaxPos() - triangleAABB.getMinPos() + glm::vec3(0.0002f));

        tri.normal = glm::normalize(normalMat * glm::vec3(mesh.vertices.at(mesh.indices.at(i)).normal));

        tri.index = index++;
        mTriangleOctree->add(tri);
        // One sentinel face beyond capacity makes oversized inputs fail as a whole.
        if (scriptFaces.size() <= navigation::GroundNavigation::MaxFaces) {
          auto points = tri.points;
          if (mirrored) std::swap(points[1], points[2]);
          scriptFaces.push_back(points);
        }
      }
    }
  }

#ifdef GAMEENGINE_PHYSX
  mPhysX.setLevelGeometry(std::move(physicsVertices), std::move(physicsIndices));
#endif
  if (scriptFaces.empty()) mScriptNavigation.reset();
  else {
    auto graph = std::make_shared<navigation::GroundNavigation>();
    if (graph->Rebuild(scriptFaces, mRenderData.rdMaxLevelGroundSlopeAngle)) mScriptNavigation = std::move(graph);
    else {
      mScriptNavigation.reset();
      Logger::log(1, "Script navigation: level geometry exceeds the face limit or has invalid slope settings\n");
    }
  }

  mLevelOctreeMesh->vertices.clear();

  glm::vec4 octreeColor = glm::vec4(1.0f, 1.0f, 1.0, 1.0f);
  const std::vector<BoundingBox3D> treeBoxes = mTriangleOctree->getTreeBoxes();
  for (const auto& box : treeBoxes) {
    AABB boxAABB{};
    boxAABB.create(box.getFrontTopLeft());
    boxAABB.addPoint(box.getFrontTopLeft() + box.getSize());

    std::shared_ptr<VkLineMesh> instanceLines = boxAABB.getAABBLines(octreeColor);
    mLevelOctreeMesh->vertices.insert(mLevelOctreeMesh->vertices.end(), instanceLines->vertices.begin(), instanceLines->vertices.end());
  }

  if (!mLevelOctreeMesh->vertices.empty()) {
    mUploadToVBOTimer.start();
    VertexBuffer::uploadData(mRenderData, mLevelOctreeVertexBuffer, *mLevelOctreeMesh);
    mRenderData.rdUploadToVBOTime += mUploadToVBOTimer.stop();
  }
}

void VkRenderer::generateLevelWireframe() {
  mLevelWireframeMesh->vertices.clear();
  mRenderData.rdLevelWireframeMiniMapMesh->vertices.clear();

  float r = 0.0f;
  float g = 0.0f;
  float b = 0.0f;

  for (const auto& level : mModelInstCamData.micLevels) {
    if (level->getTriangleCount() == 0) {
      continue;
    }
    Logger::log(1, "%s: generating wireframe data for level '%s'\n", __FUNCTION__, level->getLevelFileName().c_str());
    const auto& levelMeshes = level->getLevelMeshes();
    glm::mat4 transformMat = level->getWorldTransformMatrix();
    glm::mat3 normalMat = level->getNormalTransformMatrix();

    for (const auto& mesh : levelMeshes) {
      VkLineVertex vert;
      VkLineVertex normalVert;

      /* generate different colors per mesh */
      r = std::fmod(r + 0.66f, 1.0f);
      g = std::fmod(g + 0.81f, 1.0f);
      b = std::fmod(b + 0.75f, 1.0f);
      vert.color = glm::vec3(r, g, b);
      normalVert.color = glm::vec3(0.6, 0.0f, 0.6f);

      for (int i = 0; i < mesh.indices.size(); i += 3) {
        /* move wireframe overdraw a bit above the planes */
        glm::vec3 point0 = transformMat * glm::vec4(glm::vec3(mesh.vertices.at(mesh.indices.at(i)).position), 1.0f);
        glm::vec3 point1 = transformMat * glm::vec4(glm::vec3(mesh.vertices.at(mesh.indices.at(i + 1)).position), 1.0f);
        glm::vec3 point2 = transformMat * glm::vec4(glm::vec3(mesh.vertices.at(mesh.indices.at(i + 2)).position), 1.0f);

        glm::vec3 normal0 = glm::normalize(normalMat * glm::vec3(mesh.vertices.at(mesh.indices.at(i)).normal));
        glm::vec3 normal1 = glm::normalize(normalMat * glm::vec3(mesh.vertices.at(mesh.indices.at(i + 1)).normal));
        glm::vec3 normal2 = glm::normalize(normalMat * glm::vec3(mesh.vertices.at(mesh.indices.at(i + 2)).normal));

        /* move vertices in direction of normal  */
        vert.position = point0 + normal0 * 0.005f;
        mLevelWireframeMesh->vertices.emplace_back(vert);
        mRenderData.rdLevelWireframeMiniMapMesh->vertices.emplace_back(vert);
        vert.position = point1 + normal1 * 0.005f;
        mLevelWireframeMesh->vertices.emplace_back(vert);
        mRenderData.rdLevelWireframeMiniMapMesh->vertices.emplace_back(vert);

        vert.position = point1 + normal1 * 0.005f;
        mLevelWireframeMesh->vertices.emplace_back(vert);
        mRenderData.rdLevelWireframeMiniMapMesh->vertices.emplace_back(vert);
        vert.position = point2 + normal2 * 0.005f;
        mLevelWireframeMesh->vertices.emplace_back(vert);
        mRenderData.rdLevelWireframeMiniMapMesh->vertices.emplace_back(vert);

        vert.position = point2 + normal2 * 0.005f;
        mLevelWireframeMesh->vertices.emplace_back(vert);
        mRenderData.rdLevelWireframeMiniMapMesh->vertices.emplace_back(vert);
        vert.position = point0 + normal0 * 0.005f;
        mLevelWireframeMesh->vertices.emplace_back(vert);
        mRenderData.rdLevelWireframeMiniMapMesh->vertices.emplace_back(vert);

        /* draw normal vector in the middle of the triangle */
        glm::vec3 normalPos = (point0 + point1 + point2) / 3.0f;
        normalVert.position = normalPos;
        mLevelWireframeMesh->vertices.emplace_back(normalVert);
        normalVert.position = normalPos + normal0;
        mLevelWireframeMesh->vertices.emplace_back(normalVert);
      }
    }
  }

  if (!mLevelWireframeMesh->vertices.empty()) {
    mUploadToVBOTimer.start();
    VertexBuffer::uploadData(mRenderData, mLevelWireframeVertexBuffer, *mLevelWireframeMesh);
    mRenderData.rdUploadToVBOTime += mUploadToVBOTimer.stop();
  }

  /* adjust color for mini map */
  std::transform(mRenderData.rdLevelWireframeMiniMapMesh->vertices.begin(),
    mRenderData.rdLevelWireframeMiniMapMesh->vertices.end(),
    mRenderData.rdLevelWireframeMiniMapMesh->vertices.begin(),
    [](VkLineVertex& v) {
      v.color = glm::vec3(0.0f, 1.0f, 1.0f);
      return v;
    }
  );
}

std::vector<int> VkRenderer::getNavTargets() {
  std::vector<int> targets;
  for (const auto& model : mModelInstCamData.micModelList) {
    if (!model->isNavigationTarget()) {
      continue;
    }
    std::string modelName = model->getModelFileName();
    for (auto& instance : mModelInstCamData.micAssimpInstancesPerModel[modelName]) {
      InstanceSettings settings = instance->getInstanceSettings();
      targets.emplace_back(settings.isInstanceIndexPosition);
    }
  }

  return targets;
}

void VkRenderer::updateTriangleCount() {
  mRenderData.rdTriangleCount = 0;
  for (const auto& instance : mModelInstCamData.micAssimpInstances) {
    mRenderData.rdTriangleCount += instance->getModel()->getTriangleCount();
  }
}

void VkRenderer::updateLevelTriangleCount() {
  mRenderData.rdLevelTriangleCount = 0;
  for (const auto& level : mModelInstCamData.micLevels) {
    mRenderData.rdLevelTriangleCount += level->getTriangleCount();
  }
}

void VkRenderer::assignInstanceIndices() {
  for (size_t i = 0; i < mModelInstCamData.micAssimpInstances.size(); ++i) {
    mModelInstCamData.micAssimpInstances.at(i)->setInstanceIndexPosition(static_cast<int>(i));
  }

  for (const auto& modelType : mModelInstCamData.micAssimpInstancesPerModel) {
    for (size_t i = 0; i < modelType.second.size(); ++i) {
      modelType.second.at(i)->setInstancePerModelIndexPosition(static_cast<int>(i));
    }
  }

  /* update also when number of instances has changed */
  mOctree->clear();
  /* skip null instance */
  for (size_t i = 1; i < mModelInstCamData.micAssimpInstances.size(); ++i) {
    mOctree->add(mModelInstCamData.micAssimpInstances.at(i)->getInstanceIndexPosition());
  }

}

void VkRenderer::cloneCamera() {
  std::shared_ptr<Camera> currentCam = mModelInstCamData.micCameras.at(mModelInstCamData.micSelectedCamera);
  std::shared_ptr<Camera> newCam = std::make_shared<Camera>();

  CameraSettings settings = currentCam->getCameraSettings();
  settings.csCamName = generateUniqueCameraName(settings.csCamName);
  newCam->setCameraSettings(settings);

  mModelInstCamData.micCameras.emplace_back(newCam);
  mModelInstCamData.micSelectedCamera = mModelInstCamData.micCameras.size() - 1;
}

void VkRenderer::deleteCamera() {
  mModelInstCamData.micCameras.erase(mModelInstCamData.micCameras.begin() + mModelInstCamData.micSelectedCamera);
  mModelInstCamData.micSelectedCamera = mModelInstCamData.micCameras.size() - 1;
}

std::string VkRenderer::generateUniqueCameraName(std::string camBaseName) {
  std::string camName = camBaseName;
  std::string matches("01234567890");

  while (checkCameraNameUsed(camName)) {
    const auto iter = std::find_first_of(camName.begin(), camName.end(), matches.begin(), matches.end());
    if (iter == camName.end()) {
      camName.append("1");
    } else {
      std::string cameraNameString = camName.substr(0, std::distance(camName.begin(), iter));
      std::string cameraNumString = camName.substr(std::distance(camName.begin(), iter));
      int cameraNumber = std::stoi(cameraNumString);
      camName = cameraNameString + std::to_string(++cameraNumber);
    }
  }
  return camName;
}

bool VkRenderer::checkCameraNameUsed(std::string cameraName) {
  for (const auto& cam : mModelInstCamData.micCameras) {
    if (cam->getCameraSettings().csCamName == cameraName) {
      return true;
    }
  }

  return false;
}

void VkRenderer::setSize(unsigned int width, unsigned int height) {
  cancelGameUIPointer(); // Hit testing must wait for a frame at the new framebuffer size.
  /* handle minimize */
  if (width == 0 || height == 0) {
    return;
  }

  mRenderData.rdWidth = width;
  mRenderData.rdHeight = height;

  /* Vulkan detects changes and recreates swapchain */
  Logger::log(1, "%s: resized window to %ix%i\n", __FUNCTION__, width, height);
}

void VkRenderer::setConfigDirtyFlag(bool flag) {
  mConfigIsDirty = flag;
  if (getConfigDirtyFlag()) {
    mWindowTitleDirtySign = "*";
  } else {
    mWindowTitleDirtySign = " ";
  }
  setModeInWindowTitle();
}

bool VkRenderer::getConfigDirtyFlag() {
  return mConfigIsDirty || mRenderData.rdPointLights != mSavedPointLights ||
    mModelInstCamData.micAudioMix != mSavedAudioMix || mRenderData.rdSkyboxFile != mSavedSkyboxFile ||
    mRenderData.rdDrawSkybox != mSavedDrawSkybox;
}

void VkRenderer::setModeInWindowTitle() {
  mModelInstCamData.micSetWindowTitleFunction(mOrigWindowTitle + " (" +
  mRenderData.mAppModeMap.at(mRenderData.rdApplicationMode) + " Mode)" +
  mWindowTitleDirtySign);
}

VkRenderer::~VkRenderer() {
  // The host callbacks reference renderer members. Run the callbacks before member teardown.
  mScriptRuntime.Stop();
}

bool VkRenderer::scriptActionsEnabled() const {
  if (mRenderData.rdApplicationMode != appMode::play || rebindContext.awaitingKey ||
      mRenderData.rdShowControlsHelpRequest || !glfwGetWindowAttrib(mRenderData.rdWindow, GLFW_FOCUSED) ||
      glfwGetWindowAttrib(mRenderData.rdWindow, GLFW_ICONIFIED)) return false;
  if (mStandaloneGame || !ImGui::GetCurrentContext()) return true;
  const auto& io = ImGui::GetIO();
  return !io.WantCaptureKeyboard && !io.WantTextInput && !io.WantCaptureMouse;
}

bool VkRenderer::isScriptActionKey(int key) const {
  const auto& engine = gControls.getKeyBindings();
  return scripting::IsInputKeyCode(key) && key != engine.appModeEdit && key != engine.appModePlay &&
      key != engine.appModeView && key != engine.applicationMode && key != engine.toggleFullscreen &&
      key != engine.showControlsHelpRequest && key != engine.prevSelectedCamera && key != engine.nextSelectedCamera;
}

void VkRenderer::handleWindowFocus(bool focused) {
  if (focused) return;
  cancelGameUIPointer();
  mGameUICapturedButtons = 0;
  mGameUICapturedKeys.reset();
  mGameUIPads = {};
  mInputActions.Reset();
  mActionChanges.clear();
  mActionScroll = glm::vec2(0);
  mScriptInput = {};
  mHaveScriptMouse = false;
}

void VkRenderer::recordActionChange(scripting::InputDevice device, int code, int action) {
  if (!scriptActionsEnabled() || (action != GLFW_PRESS && action != GLFW_RELEASE)) return;
  if (mActionChanges.size() >= 256) { // Rebaseline rather than fabricate edges from a partial sequence.
    mActionChanges.clear();
    mInputActions.Reset();
  }
  mActionChanges.push_back({device, code, action == GLFW_PRESS});
}

void VkRenderer::sampleScriptInput() {
  auto* window = mRenderData.rdWindow;
  const bool focused = glfwGetWindowAttrib(window, GLFW_FOCUSED) && !glfwGetWindowAttrib(window, GLFW_ICONIFIED);
  if (!focused) {
    mScriptInput = {};
    mScriptInput.focused = false;
    mHaveScriptMouse = false;
  } else {
    mScriptInput.focused = true;
    double x, y;
    glfwGetCursorPos(window, &x, &y);
    const glm::vec2 mouse(static_cast<float>(x), static_cast<float>(y));
    mScriptInput.mouseDelta = mHaveScriptMouse && !mGameUICursor ? mouse - mPreviousScriptMouse : glm::vec2(0);
    mScriptInput.mousePosition = mPreviousScriptMouse = mouse;
    mHaveScriptMouse = true;
  }
  scripting::InputDevices devices;
  const bool actionsEnabled = scriptActionsEnabled();
  if (focused) {
    for (int key = GLFW_KEY_SPACE; key <= GLFW_KEY_LAST; ++key) {
      if (!scripting::IsInputKeyCode(key)) continue;
      if (!gameUIOwnsKey(key) && glfwGetKey(window, key) == GLFW_PRESS) {
        mScriptInput.down.insert(key);
        if (actionsEnabled && isScriptActionKey(key)) devices.keys.set(key);
      } else mScriptInput.down.erase(key);
    }
  }
  if (actionsEnabled) {
    for (int i = 0; i < scripting::MaxMouseButtons; ++i)
      devices.mouse[i] = !(mGameUICapturedButtons & (1u << i)) && glfwGetMouseButton(window, i) == GLFW_PRESS;
    for (int i = 0; i < scripting::MaxGamepads; ++i) {
      GLFWgamepadstate state{};
      if (!glfwGetGamepadState(GLFW_JOYSTICK_1 + i, &state)) continue;
      auto& pad = devices.pads[i];
      pad.connected = true;
      for (int b = 0; b < scripting::MaxGamepadButtons; ++b) pad.buttons[b] = state.buttons[b] == GLFW_PRESS;
      for (int a = 0; a < scripting::MaxGamepadAxes; ++a) {
        const float value = state.axes[a];
        pad.axes[a] = a >= GLFW_GAMEPAD_AXIS_LEFT_TRIGGER ? (value + 1.0f) * 0.5f : value;
      }
    }
  }
  if (mRenderData.rdApplicationMode == appMode::play) routeGameUIGamepads(devices);
  mInputActions.Evaluate(devices, mActionChanges, actionsEnabled, mScriptInput);
  mScriptInput.mouseScrollDelta = actionsEnabled && !mScriptInput.resetActionEdges ? mActionScroll : glm::vec2(0);
  mActionChanges.clear();
  mActionScroll = glm::vec2(0);
}

std::shared_ptr<Camera> VkRenderer::activeRenderCamera() const {
  if (mRenderData.rdApplicationMode == appMode::play) return mPlayCameras.Active();
  const auto& cameras = mModelInstCamData.micCameras;
  const auto index = mModelInstCamData.micSelectedCamera;
  return index >= 0 && static_cast<std::size_t>(index) < cameras.size() ? cameras[index] : nullptr;
}

void VkRenderer::setAppMode(appMode newMode, bool scriptsReady) {
  const auto oldMode = mRenderData.rdApplicationMode;
  if (oldMode == appMode::edit && newMode != oldMode) finishEditorPoseEdit();
  if (newMode != appMode::play) mPlayAfterScriptBuild = false;
  if (!scriptsReady && newMode == appMode::play && oldMode != appMode::play && !mProjectScripts.Name().empty()) {
    mPlayAfterScriptBuild = mProjectScripts.IsCompiling() || mProjectScripts.PreparePlay();
    return;
  }
  std::optional<scripting::PreparedScriptScene> entry;
  if (newMode == appMode::play && oldMode != appMode::play) {
    mPhysX.clear(true); // A previous View-mode simulation is not part of the authored scene.
    mPlayEntrySelection = mModelInstCamData.micSelectedInstance;
    mPlayEntryLighting = {mRenderData.rdTimeOfDay, mRenderData.rdLightSourceAngleEastWest,
        mRenderData.rdLightSourceAngleNorthSouth, mRenderData.rdLightSourceIntensity, mRenderData.rdLightSourceColor};
    try {
      captureScriptScenes();
      entry = prepareScriptScene(scripting::ScriptEntryScene);
    } catch (const std::exception& e) {
      Logger::log(1, "Scene: preparing Play entry: %s\n", e.what());
    }
    if (!entry) {
      retireImportedPlayLevels();
      mScriptScenes.clear();
      Logger::log(1, "Scene: could not initialize Play entry; leaving editor scene active\n");
      return;
    }
  }
  if (oldMode != newMode) {
    mMouseLock = false;
    mMouseMove = false;
    if (oldMode == appMode::play) {
      mScriptRuntime.Stop(false);
      mPlayGameUI.clear();
      cancelGameUIPointer();
      mGameUICursor = false;
      mGameUICapturedButtons = 0;
      mGameUICapturedKeys.reset();
      mGameUIPads = {};
      mPlayCameras.Stop();
      updateControlledInstance(nullptr);
      mRuntimeFollowCamera.reset();
      mPhysX.clear(true);
      mPhysX.setLayerCollisions({});
      if (auto* audio = mModelInstCamData.micAudioManager) audio->clearScene();
      mPlayBehaviors.reset();
      mScriptHiddenInstances.clear();
      restorePlayLevels();
      mScriptScenes.clear();
      retireImportedPlayLevels();
      mModelInstCamData.micAssimpInstances = std::move(mPlayEntryInstances);
      mModelInstCamData.micAssimpInstancesPerModel = std::move(mPlayEntryPerModel);
      mModelInstCamData.micSelectedInstance = mPlayEntrySelection;
      mRenderData.rdTimeOfDay = mPlayEntryLighting.timeStamp;
      mRenderData.rdLightSourceAngleEastWest = mPlayEntryLighting.lightAngleEW;
      mRenderData.rdLightSourceAngleNorthSouth = mPlayEntryLighting.lightAngleNS;
      mRenderData.rdLightSourceIntensity = mPlayEntryLighting.lightIntensity;
      mRenderData.rdLightSourceColor = mPlayEntryLighting.lightColor;
      assignInstanceIndices(); updateTriangleCount();
      resetCollisionData();
    }
  }
  if (newMode == appMode::edit) {
    updateControlledInstance(nullptr);
    mPhysX.clear(true);
  }
  mRenderData.rdApplicationMode = newMode;
  userInterface.mHideEditor = newMode == appMode::play;
  if (entry) {
    mFirstPlayFrame = true;
    mMousePick = false;
    // Stop any View-mode movement before moving the original editor instances out of the renderer.
    updateControlledInstance(nullptr);
    mPlayEntryInstances = std::move(mModelInstCamData.micAssimpInstances);
    mPlayEntryPerModel = std::move(mModelInstCamData.micAssimpInstancesPerModel);
    mPhysX.setLayerCollisions(mProjectScripts.Catalog().collisions);
    if (auto* audio = mModelInstCamData.micAudioManager) audio->beginPlay(mProjectScripts.Directory());
    entry->publish(); // Render only Play-owned instances; editor instances are not mutated by scripts.
    mScriptInput = {};
    mHaveScriptMouse = false;
    mInputActions.Start(mProjectScripts.Inputs());
    mActionChanges.clear();
    mActionScroll = glm::vec2(0);
    checkMouseEnable(); // Set cursor mode before establishing the input baseline.
    sampleScriptInput();
    mScriptRuntime.Start(mProjectScripts.Registry(), std::move(entry->bindings), mProjectScripts.Name(),
                         mProjectScripts.ModuleLease(), makeScriptWorld(), mScriptInput, true);
  }
  setModeInWindowTitle();
  checkMouseEnable();
}

void VkRenderer::toggleFullscreen() {
  mRenderData.rdFullscreen = mRenderData.rdFullscreen ? false : true;

  static int xPos = 0;
  static int yPos = 0;
  static int width = mRenderData.rdWidth;
  static int height = mRenderData.rdHeight;
  if (mRenderData.rdFullscreen) {
    /* save position and resolution */
    glfwGetWindowPos(mRenderData.rdWindow, &xPos, &yPos);
    glfwGetWindowSize(mRenderData.rdWindow, &width, &height);

    GLFWmonitor* monitor = glfwGetPrimaryMonitor();
    const GLFWvidmode* mode = glfwGetVideoMode(monitor);
    glfwSetWindowMonitor(mRenderData.rdWindow, monitor, 0, 0, mode->width, mode->height, mode->refreshRate);
  } else {
    glfwSetWindowMonitor(mRenderData.rdWindow, nullptr, xPos, yPos, width, height, 0);
  }
}

void VkRenderer::checkMouseEnable() {
  if (!mGameUICursor && (mMouseLock || mMouseMove || mRenderData.rdApplicationMode == appMode::play)) {
    glfwSetInputMode(mRenderData.rdWindow, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
    /* enable raw mode if possible */
    if (glfwRawMouseMotionSupported()) {
      glfwSetInputMode(mRenderData.rdWindow, GLFW_RAW_MOUSE_MOTION, GLFW_TRUE);
    }
  } else {
    if (glfwRawMouseMotionSupported()) {
      glfwSetInputMode(mRenderData.rdWindow, GLFW_RAW_MOUSE_MOTION, GLFW_FALSE);
    }
    glfwSetInputMode(mRenderData.rdWindow, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
  }
}

void VkRenderer::handleKeyEvents(int key, int scancode, int action, int mods) {
  if (!rebindContext.awaitingKey && gameUIKey(key, action, mods)) return;
  if (mRenderData.rdApplicationMode == appMode::play && key != GLFW_KEY_UNKNOWN) {
    if (action == GLFW_PRESS) { mScriptInput.down.insert(key); mScriptInput.pressed.insert(key); }
    if (action == GLFW_RELEASE) { mScriptInput.down.erase(key); mScriptInput.released.insert(key); }
  }
    /* TEST */
    if (rebindContext.awaitingKey && action == GLFW_PRESS) {
        if (rebindContext.targetKey != nullptr) {
            *rebindContext.targetKey = key;
        }

        rebindContext.targetKey = nullptr;
        rebindContext.awaitingKey = false;
        return; 
    }
    //----------------------------------------------------

  if (isScriptActionKey(key)) recordActionChange(scripting::InputDevice::Key, key, action);

    /* forward to ImGui only when in edit mode */
  if (mRenderData.rdApplicationMode != appMode::play) {
    const ImGuiIO& io = ImGui::GetIO();
    if (io.WantCaptureKeyboard || io.WantTextInput) {
      return;
    }
  }

  // React to the mode key itself, not unrelated events while it is held down.
  if (action == GLFW_PRESS) {
    const auto& bindings = gControls.getKeyBindings();
    if (mStandaloneGame && key == bindings.appModeEdit) { doExitApplication(); return; }
    if (mStandaloneGame && (key == bindings.appModePlay || key == bindings.appModeView || key == bindings.applicationMode)) return;
    if (key == bindings.appModeEdit) setAppMode(appMode::edit);
    else if (key == bindings.appModePlay) setAppMode(appMode::play);
    else if (key == bindings.appModeView) setAppMode(appMode::view);
    else if (key == bindings.applicationMode) {
      const auto mode = mRenderData.rdApplicationMode;
      setAppMode((mods & GLFW_MOD_SHIFT) ? --mode : ++mode);
    }
  }

  /* toggle between full-screen and window mode by pressing F11 */
  if (glfwGetKey(mRenderData.rdWindow, gControls.getKeyBindings().toggleFullscreen) == GLFW_PRESS) {
    toggleFullscreen();
  }

  /* use F1 to show help text */
  if (glfwGetKey(mRenderData.rdWindow, gControls.getKeyBindings().showControlsHelpRequest) == GLFW_PRESS) {
    mRenderData.rdShowControlsHelpRequest = true;
  }

  if (mRenderData.rdApplicationMode == appMode::edit) {
    /* instance edit modes */
    if (glfwGetKey(mRenderData.rdWindow, gControls.getKeyBindings().instanceEditModeMove) == GLFW_PRESS) {
      instanceEditMode oldMode = mRenderData.rdInstanceEditMode;
      mRenderData.rdInstanceEditMode = instanceEditMode::move;
      mModelInstCamData.micSettingsContainer->applyChangeEditMode(mRenderData.rdInstanceEditMode, oldMode);
    }
    if (glfwGetKey(mRenderData.rdWindow, gControls.getKeyBindings().instanceEditModeRotate) == GLFW_PRESS) {
      instanceEditMode oldMode = mRenderData.rdInstanceEditMode;
      mRenderData.rdInstanceEditMode = instanceEditMode::rotate;
      mModelInstCamData.micSettingsContainer->applyChangeEditMode(mRenderData.rdInstanceEditMode, oldMode);
    }
    if (glfwGetKey(mRenderData.rdWindow, gControls.getKeyBindings().instanceEditModeScale) == GLFW_PRESS) {
      instanceEditMode oldMode = mRenderData.rdInstanceEditMode;
      mRenderData.rdInstanceEditMode = instanceEditMode::scale;
      mModelInstCamData.micSettingsContainer->applyChangeEditMode(mRenderData.rdInstanceEditMode, oldMode);
    }
  }

  if (mRenderData.rdApplicationMode != appMode::play) {
    /* Menu shortcuts are shared by Edit and View. */
    if (glfwGetKey(mRenderData.rdWindow, gControls.getKeyBindings().undoLastOperation) == GLFW_PRESS &&
      (glfwGetKey(mRenderData.rdWindow, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS ||
      glfwGetKey(mRenderData.rdWindow, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS)) {
      undoLastOperation();
    }

    if (glfwGetKey(mRenderData.rdWindow, gControls.getKeyBindings().redoLastOperation) == GLFW_PRESS &&
      (glfwGetKey(mRenderData.rdWindow, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS ||
      glfwGetKey(mRenderData.rdWindow, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS)) {
      redoLastOperation();
    }

    /* new config/load/save keyboard shortcuts */
    if (glfwGetKey(mRenderData.rdWindow, gControls.getKeyBindings().newConfigRequest) == GLFW_PRESS &&
      (glfwGetKey(mRenderData.rdWindow, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS ||
      glfwGetKey(mRenderData.rdWindow, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS)) {
      mRenderData.rdNewConfigRequest = true;
    }
    if (glfwGetKey(mRenderData.rdWindow, gControls.getKeyBindings().loadConfigRequest) == GLFW_PRESS &&
      (glfwGetKey(mRenderData.rdWindow, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS ||
      glfwGetKey(mRenderData.rdWindow, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS)) {
      mRenderData.rdLoadConfigRequest = true;
    }
    if (glfwGetKey(mRenderData.rdWindow, gControls.getKeyBindings().saveConfigRequest) == GLFW_PRESS &&
      (glfwGetKey(mRenderData.rdWindow, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS ||
      glfwGetKey(mRenderData.rdWindow, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS)) {
      mRenderData.rdSaveConfigRequest = true;
    }
  }

  /* Editor exit shortcut; do not intercept a gameplay action in Play. */
  if (mRenderData.rdApplicationMode != appMode::play &&
    glfwGetKey(mRenderData.rdWindow, gControls.getKeyBindings().exitApplication) == GLFW_PRESS &&
    (glfwGetKey(mRenderData.rdWindow, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS ||
    glfwGetKey(mRenderData.rdWindow, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS)) {
    requestExitApplication();
  }

  /* toggle moving instance on Y axis when SHIFT is pressed */
  /* hack to react to both shift keys - remember which one was pressed */
  if (mMouseMove) {
    if  (glfwGetKey(mRenderData.rdWindow, gControls.getKeyBindings().instanceMoveYAxisWhenMouseIsMoved_1) == GLFW_PRESS) {
      mMouseMoveVerticalShiftKey = GLFW_KEY_LEFT_SHIFT;
      mMouseMoveVertical = true;
    }
    if  (glfwGetKey(mRenderData.rdWindow, gControls.getKeyBindings().instanceMoveYAxisWhenMouseIsMoved_2) == GLFW_PRESS) {
      mMouseMoveVerticalShiftKey = GLFW_KEY_RIGHT_SHIFT;
      mMouseMoveVertical = true;
    }
  }
  if  (glfwGetKey(mRenderData.rdWindow, mMouseMoveVerticalShiftKey) == GLFW_RELEASE) {
    mMouseMoveVerticalShiftKey = 0;
    mMouseMoveVertical = false;
  }

  /* switch cameras forward and backwards with square brackets, active in edit AND view mode */
  if (action == GLFW_PRESS && key == gControls.getKeyBindings().prevSelectedCamera) {
    if (mRenderData.rdApplicationMode == appMode::play) mPlayCameras.Cycle(-1);
    else if (mModelInstCamData.micSelectedCamera > 0) --mModelInstCamData.micSelectedCamera;
  }
  if (action == GLFW_PRESS && key == gControls.getKeyBindings().nextSelectedCamera) {
    if (mRenderData.rdApplicationMode == appMode::play) mPlayCameras.Cycle(1);
    else if (mModelInstCamData.micSelectedCamera < static_cast<int>(mModelInstCamData.micCameras.size()) - 1) ++mModelInstCamData.micSelectedCamera;
  }

  checkMouseEnable();
}

void VkRenderer::handleMouseButtonEvents(int button, int action, int mods) {
  if (gameUIMouseButton(button, action)) return;
  if (button >= 0 && button < scripting::MaxMouseButtons)
    recordActionChange(scripting::InputDevice::MouseButton, button, action);
  const auto mode = mRenderData.rdApplicationMode;
  if (mode == appMode::view) {
    // ImGui's GLFW backend already receives View mouse events.
    if (button == GLFW_MOUSE_BUTTON_RIGHT && action == GLFW_RELEASE && mMouseLock) {
      mMouseLock = false;
      checkMouseEnable();
      return;
    }
    if (ImGui::GetIO().WantCaptureMouse) return;
  } else if (mode == appMode::edit) {
    ImGuiIO& io = ImGui::GetIO();
    if (button >= 0 && button < ImGuiMouseButton_COUNT) {
      io.AddMouseButtonEvent(button, action == GLFW_PRESS);
    }
    if (button == GLFW_MOUSE_BUTTON_MIDDLE && action == GLFW_RELEASE && mMouseMove) {
      finishEditorPoseEdit(); // Release may occur over ImGui.
      checkMouseEnable();
      return;
    }
    if (io.WantCaptureMouse || io.WantTextInput) return;
  }

  /* trigger selection when left button has been released */
  if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_RELEASE
    && mRenderData.rdApplicationMode == appMode::edit) {
    mMousePick = true;
    mSavedSelectedInstanceId = mModelInstCamData.micSelectedInstance;
  }

  /* move instance around with middle button pressed */
  if (button == GLFW_MOUSE_BUTTON_MIDDLE && action == GLFW_PRESS
    && mRenderData.rdApplicationMode == appMode::edit) {
    finishEditorPoseEdit();
    auto& history = mModelInstCamData.micSettingsContainer;
    mMouseMove = history && history->beginPoseEdit(PoseEditSource::Viewport, resolveMovementInstance(),
        mModelInstCamData.micAssimpInstances);
    if  (glfwGetKey(mRenderData.rdWindow, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS) {
      mMouseMoveVerticalShiftKey = GLFW_KEY_LEFT_SHIFT;
      mMouseMoveVertical = true;
    }
    if  (glfwGetKey(mRenderData.rdWindow, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS) {
      mMouseMoveVerticalShiftKey = GLFW_KEY_RIGHT_SHIFT;
      mMouseMoveVertical = true;
    }

  }

  // Keep the cursor available for the View UI; hold RMB to look around.
  if (mode != appMode::play) {
    const auto camera = activeRenderCamera();
    if (!camera) return;
    const auto camSettings = camera->getCameraSettings();
    /* move camera view while right button is hold   */
    if (button == GLFW_MOUSE_BUTTON_RIGHT && action == GLFW_PRESS) {
      mMouseLock = true;
      mSavedCameraSettings = camSettings;
    }
    if (button == GLFW_MOUSE_BUTTON_RIGHT && action == GLFW_RELEASE) {
      mMouseLock = false;
      if (mRenderData.rdApplicationMode == appMode::edit) {
        mModelInstCamData.micSettingsContainer->applyEditCameraSettings(camera, camSettings, mSavedCameraSettings);
        setConfigDirtyFlag(true);
      }
    }
  }

  checkMouseEnable();
}

void VkRenderer::handleMousePositionEvents(double xPos, double yPos) {
    const int mouseX = static_cast<int>(xPos);
    const int mouseY = static_cast<int>(yPos);

    const int mouseMoveRelX = mouseX - mMouseXPos;
    const int mouseMoveRelY = mouseY - mMouseYPos;

    // Auch bei einem spÃƒÂ¯Ã‚Â¿Ã‚Â½teren return die Mausposition aktualisieren.
    mMouseXPos = mouseX;
    mMouseYPos = mouseY;
    if (mGameUICursor) return;

    // Mausereignisse im Edit-Modus an ImGui weitergeben.
    if (mRenderData.rdApplicationMode == appMode::edit) {
        ImGuiIO& io = ImGui::GetIO();

        io.AddMousePosEvent(
            static_cast<float>(xPos),
            static_cast<float>(yPos)
        );

        if (io.WantCaptureMouse || io.WantTextInput) {
            return;
        }
    }

    if ((mRenderData.rdApplicationMode == appMode::view && !mMouseLock) ||
        (mRenderData.rdApplicationMode == appMode::play && mScriptRuntime.IsPaused())) {
        return;
    }

    // Resolve the camera after filtering out mouse movement over the View UI.
    auto cam = activeRenderCamera();

    if (!cam) {
        return;
    }

    CameraSettings camSettings = cam->getCameraSettings();

    if (mRenderData.rdApplicationMode == appMode::edit) {
        if (camSettings.csCamType == cameraType::thirdPerson) {
            camSettings.csCamType = cameraType::thirdPerson_editMode;
        }
    }
    else if (camSettings.csCamType == cameraType::thirdPerson_editMode) {
        camSettings.csCamType = cameraType::thirdPerson;
    }

    const bool isThirdPersonCamera = camSettings.csCamType == cameraType::thirdPerson;

    const bool rotateCamera = mMouseLock || mRenderData.rdApplicationMode == appMode::play;

    if (rotateCamera) {
        camSettings.csViewAzimuth += mouseMoveRelX / 10.0f;

        if (camSettings.csViewAzimuth < 0.0f) {
            camSettings.csViewAzimuth += 360.0f;
        }

        if (camSettings.csViewAzimuth >= 360.0f) {
            camSettings.csViewAzimuth -= 360.0f;
        }

        camSettings.csViewElevation -= mouseMoveRelY / 10.0f;

        camSettings.csViewElevation = std::clamp(
            camSettings.csViewElevation,
            -89.0f,
            89.0f
        );
    }

    cam->setCameraSettings(camSettings);
    if (mRenderData.rdApplicationMode == appMode::play && rotateCamera) cam->refreshViewDirection();

    // AusgewÃƒÂ¯Ã‚Â¿Ã‚Â½hlte Instanz prÃƒÂ¯Ã‚Â¿Ã‚Â½fen, nachdem die Kamera aktualisiert wurde.
    const auto currentInstance = mMouseMove ? mModelInstCamData.micSettingsContainer->poseEditRoot(PoseEditSource::Viewport)
        : resolveMovementInstance();
    if (!currentInstance) {
        return;
    }

    // Instanzrotation auÃƒÂ¯Ã‚Â¿Ã‚Â½erhalb des Edit-Modus.
    if (mRenderData.rdApplicationMode != appMode::edit &&
        !isThirdPersonCamera && !currentInstance->scriptParented && !currentInstance->scriptKinematicPose && !currentInstance->scriptNavigationOwned && !currentInstance->scriptPhysicsRotation) {
        const float mouseXScaled = mouseMoveRelX / 10.0f;
        currentInstance->rotateInstance(mouseXScaled);
    }

    if (!mMouseMove) {
        return;
    }

    const float mouseXScaled = mouseMoveRelX / 20.0f;
    const float mouseYScaled = mouseMoveRelY / 20.0f;

    const float sinAzimuth =
        std::sin(glm::radians(camSettings.csViewAzimuth));

    const float cosAzimuth =
        std::cos(glm::radians(camSettings.csViewAzimuth));

    float modelDistance = glm::length(
        camSettings.csWorldPosition -
        currentInstance->getWorldPosition()
    ) / 50.0f;

    if (camSettings.csCamType == cameraType::firstPerson) {
        modelDistance = 0.1f;
    }

    glm::vec3 instancePos = currentInstance->getWorldPosition();
    glm::vec3 instanceRot = currentInstance->getRotation();
    float instanceScale = currentInstance->getScale();

    if (mMouseMoveVertical) {
        switch (mRenderData.rdInstanceEditMode) {
        case instanceEditMode::move:
            instancePos.y -= mouseYScaled * modelDistance;
            break;

        case instanceEditMode::rotate:
            instanceRot.y -= mouseXScaled * 5.0f;
            for (int i = 0; i < 3; ++i) instanceRot[i] = std::remainder(instanceRot[i], 360.0f);
            break;

        case instanceEditMode::scale:
            // Skalierung erfolgt im anderen Bewegungsmodus.
            break;
        }
    }
    else {
        switch (mRenderData.rdInstanceEditMode) {
        case instanceEditMode::move:
            instancePos.x +=
                mouseXScaled * modelDistance * cosAzimuth -
                mouseYScaled * modelDistance * sinAzimuth;

            instancePos.z +=
                mouseXScaled * modelDistance * sinAzimuth +
                mouseYScaled * modelDistance * cosAzimuth;

            break;

        case instanceEditMode::rotate:
            instanceRot.z -=
                (mouseXScaled * cosAzimuth -
                    mouseYScaled * sinAzimuth) * 5.0f;

            instanceRot.x +=
                (mouseXScaled * sinAzimuth +
                    mouseYScaled * cosAzimuth) * 5.0f;

            for (int i = 0; i < 3; ++i) instanceRot[i] = std::remainder(instanceRot[i], 360.0f);
            break;

        case instanceEditMode::scale:
            instanceScale -= mouseYScaled / 2.0f;
            instanceScale = std::max(0.001f, instanceScale);
            break;
        }
    }
    mModelInstCamData.micSettingsContainer->previewPoseEdit(PoseEditSource::Viewport, *currentInstance,
        {instancePos, instanceRot, instanceScale});
}

void VkRenderer::handleMouseWheelEvents(double xOffset, double yOffset) {
  if (gameUIBlocksScroll(xOffset, yOffset)) return;
  if (scriptActionsEnabled()) mActionScroll += glm::vec2(xOffset, yOffset);
  /* forward to ImGui only when in edit mode */
  if (mRenderData.rdApplicationMode == appMode::edit) {
    ImGuiIO& io = ImGui::GetIO();
    io.AddMouseWheelEvent((float)xOffset, (float)yOffset);

    /* hide from application if above ImGui window */
    if (io.WantCaptureMouse || io.WantTextInput) {
      return;
    }
  }

  if (mRenderData.rdApplicationMode == appMode::edit) {
    if  (glfwGetKey(mRenderData.rdWindow, gControls.getKeyBindings().zoomUpMovement) == GLFW_PRESS) {
      mMouseWheelScaleShiftKey = GLFW_KEY_LEFT_SHIFT;
      mMouseWheelScale = 4.0f;
    }
    /*
    if  (glfwGetKey(mRenderData.rdWindow, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS) {
      mMouseWheelScaleShiftKey = GLFW_KEY_RIGHT_SHIFT;
      mMouseWheelScale = 4.0f;
    }
    */
    if  (glfwGetKey(mRenderData.rdWindow, mMouseWheelScaleShiftKey) == GLFW_RELEASE) {
      mMouseWheelScaleShiftKey = 0;
      mMouseWheelScale = 1.0f;
    }

    /* save timestamp of last scroll activity to check of scroll inactivity */
    mMouseWheelScrolling = true;
    mMouseWheelLastScrollTime = std::chrono::steady_clock::now();

    std::shared_ptr<Camera> cam = mModelInstCamData.micCameras.at(mModelInstCamData.micSelectedCamera);
    CameraSettings camSettings = cam->getCameraSettings();
    mSavedCameraWheelSettings = camSettings;

    if (camSettings.csCamProjection == cameraProjection::perspective) {
      int fieldOfView = camSettings.csFieldOfView - yOffset * mMouseWheelScale;
      fieldOfView = std::clamp(fieldOfView, 40, 100);
      camSettings.csFieldOfView = fieldOfView;
    } else {
      float orthoScale = camSettings.csOrthoScale - yOffset * mMouseWheelScale;
      orthoScale = std::clamp(orthoScale, 1.0f, 50.0f);
      camSettings.csOrthoScale = orthoScale;
    }
    cam->setCameraSettings(camSettings);
  }
}

std::shared_ptr<AssimpInstance> VkRenderer::resolveMovementInstance() const {
  const auto& instances = mModelInstCamData.micAssimpInstances;
  const int index = mModelInstCamData.micSelectedInstance;
  return index > 0 && static_cast<size_t>(index) < instances.size() ? instances[index] : nullptr;
}

void VkRenderer::updateControlledInstance(const std::shared_ptr<AssimpInstance>& instance) {
  const auto previous = mControlledInstance.lock();
  if (previous == instance) return;
  if (previous) {
    previous->stopInstance();
    if (mModelInstCamData.micStopFootstepCallbackFunction) {
      mModelInstCamData.micStopFootstepCallbackFunction();
    }
  }
  mControlledInstance = instance;
}

void VkRenderer::handleMovementKeys(float deltaTime) {
  const auto gameplayKey = [this](int key) {
    return gameUIOwnsKey(key) ? GLFW_RELEASE : glfwGetKey(mRenderData.rdWindow, key);
  };
  mRenderData.rdMoveForward = 0;
  mRenderData.rdMoveRight = 0;
  mRenderData.rdMoveUp = 0;

  if (mRenderData.rdApplicationMode != appMode::play) {
    ImGuiIO& io = ImGui::GetIO();

    /* hide from application if above ImGui window */
    if (io.WantCaptureKeyboard || io.WantTextInput) {
      updateControlledInstance(nullptr);
      return;
    }
  }

  /* do not accept input whenever any dialog request comes in */
  if (mRenderData.rdRequestApplicationExit || mRenderData.rdNewConfigRequest ||
    mRenderData.rdLoadConfigRequest || mRenderData.rdSaveConfigRequest) {
    return;
  }

  auto cam = activeRenderCamera();

  if (!cam) {
      return;
  }

  const auto currentInstance = resolveMovementInstance();

  /* camera movement */
  CameraSettings camSettings = cam->getCameraSettings();
  if (mRenderData.rdApplicationMode == appMode::edit ||
      (mRenderData.rdApplicationMode == appMode::view && camSettings.csCamType == cameraType::free && !currentInstance)) {
    if (gameplayKey(gControls.getKeyBindings().forward) == GLFW_PRESS) {
      mRenderData.rdMoveForward += 4;
    }
    if (gameplayKey(gControls.getKeyBindings().backward) == GLFW_PRESS) {
      mRenderData.rdMoveForward -= 4;
    }

    if (gameplayKey(gControls.getKeyBindings().left) == GLFW_PRESS) {
      mRenderData.rdMoveRight -= 4;
    }
    if (gameplayKey(gControls.getKeyBindings().right) == GLFW_PRESS) {
      mRenderData.rdMoveRight += 4;
    }

    if (gameplayKey(gControls.getKeyBindings().up) == GLFW_PRESS) {
      mRenderData.rdMoveUp += 4;
    }
    if (gameplayKey(gControls.getKeyBindings().down) == GLFW_PRESS) {
      mRenderData.rdMoveUp -= 4;
    }

    /* speed up movement with shift */
    if ((gameplayKey(gControls.getKeyBindings().speedUpMovement_1) == GLFW_PRESS) ||
        (gameplayKey(gControls.getKeyBindings().speedUpMovement_2) == GLFW_PRESS)) {
      mRenderData.rdMoveForward *= 5;
      mRenderData.rdMoveRight *= 5;
      mRenderData.rdMoveUp *= 5;
    }
  }

  /* instance movement */
  if (!currentInstance || currentInstance->scriptParented || currentInstance->scriptKinematicPose || currentInstance->scriptNavigationOwned) {

      // Ohne ausgewÃƒÂ¯Ã‚Â¿Ã‚Â½hlte Instanz auch SchrittgerÃƒÂ¯Ã‚Â¿Ã‚Â½usche stoppen.
      if (mModelInstCamData.micStopFootstepCallbackFunction) {
          mModelInstCamData.micStopFootstepCallbackFunction();
      }

      return;
  }

  const bool thirdPerson = camSettings.csCamType == cameraType::thirdPerson ||
      camSettings.csCamType == cameraType::thirdPerson_editMode;
  if (mRenderData.rdApplicationMode != appMode::edit) {
    /* reset state to idle in every frame first */
    moveState state = moveState::idle;
    moveState nextState = moveState::idle;
    moveDirection dir = moveDirection::none;

    float forwardInput = 0.0f;
    float rightInput = 0.0f;

    /* then check for movement and actions */
    if (gameplayKey(gControls.getKeyBindings().left) == GLFW_PRESS) {
        rightInput -= 1.0f;
        state = moveState::walk;
        if (!thirdPerson) {
            dir |= moveDirection::left;
        } 
    }
    if (gameplayKey(gControls.getKeyBindings().right) == GLFW_PRESS) {
        rightInput += 1.0f;
        state = moveState::walk;
        if (!thirdPerson) {
            dir |= moveDirection::right;
        }
    }

    if (gameplayKey(gControls.getKeyBindings().forward) == GLFW_PRESS) {
        forwardInput += 1.0f;
        state = moveState::walk;
        if (!thirdPerson) {
            dir |= moveDirection::forward;
        }
    }
    
    if (gameplayKey(gControls.getKeyBindings().backward) == GLFW_PRESS) {
        forwardInput -= 1.0f;
        state = moveState::walk;
        if (!thirdPerson) {
            dir |= moveDirection::back;
        }
    }
    
    const auto& bindings = gControls.getKeyBindings();

    const bool sprintPressed =
        gameplayKey(bindings.speedUpMovement_1) == GLFW_PRESS ||
        gameplayKey(bindings.speedUpMovement_2) == GLFW_PRESS;

    const bool moving = forwardInput != 0.0f || rightInput != 0.0f;
    state = moving ? (sprintPressed ? moveState::run : moveState::walk) : moveState::idle;

    if (thirdPerson) {
        glm::vec3 worldMoveDirection =
            cam->mViewDirection * forwardInput + cam->mRightDirection * rightInput;
        worldMoveDirection.y = 0.0f;

        const float moveLengthSquared =
            glm::dot(worldMoveDirection, worldMoveDirection);

        if (moveLengthSquared > 0.0001f) {
            worldMoveDirection /= std::sqrt(moveLengthSquared);

            // Die Geh-/Laufanimation erhÃƒÂ¯Ã‚Â¿Ã‚Â½lt eine gÃƒÂ¯Ã‚Â¿Ã‚Â½ltige Bewegungsrichtung.
            dir |= moveDirection::forward;

            const float targetYaw = glm::degrees(
                std::atan2(worldMoveDirection.x, worldMoveDirection.z)
            );

            glm::vec3 rotation = currentInstance->getRotation();
            const float angleDifference =
                std::remainder(targetYaw - rotation.y, 360.0f);

            constexpr float turnSpeed = 8.0f;
            const float turnAmount =
                std::clamp(turnSpeed * deltaTime, 0.0f, 1.0f);

            rotation.y += angleDifference * turnAmount;
            if (!currentInstance->scriptPhysicsRotation) currentInstance->rotateInstance(rotation);
        }
    }

    currentInstance->updateInstanceState(state, dir);

    if (gameplayKey(gControls.getKeyBindings().moveStateRoll) == GLFW_PRESS) {
      nextState = moveState::roll;
    }
    if (gameplayKey(gControls.getKeyBindings().moveStatePunch) == GLFW_PRESS) {
      nextState = moveState::punch;
    }
    if (gameplayKey(gControls.getKeyBindings().moveStateKick) == GLFW_PRESS) {
      nextState = moveState::kick;
    }
    if (gameplayKey(gControls.getKeyBindings().moveStateWave) == GLFW_PRESS) {
      nextState = moveState::wave;
    }
    if (gameplayKey(gControls.getKeyBindings().moveStateInteract) == GLFW_PRESS) {
      nextState = moveState::interact;
      if (mRenderData.rdInteraction) {
        if (mRenderData.rdInteractWithInstanceId > 0) {
          addBehaviorEvent(getInstanceById(mRenderData.rdInteractWithInstanceId), nodeEvent::interaction);
        }
      }
    }
    if (gameplayKey(gControls.getKeyBindings().moveStatePick) == GLFW_PRESS) {
      nextState = moveState::pick;
    }
    if (gameplayKey(gControls.getKeyBindings().moveStateJumpOrHop) == GLFW_PRESS) {
      if (state == moveState::walk || state == moveState::run) {
        nextState = moveState::jump;
      } else {
        nextState = moveState::hop;
      }
    }
    currentInstance->setNextInstanceState(nextState);
  }
}

std::optional<PhysXSceneQueryHit> VkRenderer::raycastSceneShapes(const glm::vec3& origin, const glm::vec3& direction,
                                                                  float distance, const AssimpInstance* ignore) const {
  return mPhysX.raycastSceneShapes(origin, direction, distance, ignore);
}

std::optional<PhysXHitZoneHit> VkRenderer::raycastHitZones(const glm::vec3& origin, const glm::vec3& direction,
                                                           float distance, const AssimpInstance* ignore) const {
  return mPhysX.raycastHitZones(origin, direction, distance, ignore);
}

void VkRenderer::updatePhysXContacts() {
  mModelInstCamData.micInstanceCollisions = mPhysX.getInstanceContacts();
  mRenderData.rdNumberOfCollisions = mModelInstCamData.micInstanceCollisions.size();
  mRenderData.rdNumberOfTriggerOverlaps = mPhysX.getTriggerOverlaps().size();
  const float slope = glm::cos(glm::radians(mRenderData.rdMaxLevelGroundSlopeAngle));
  for (const auto& instance : mModelInstCamData.micAssimpInstances) {
    if (!instance || instance->getInstanceIndexPosition() <= 0) continue;
    const auto hit = mPhysX.groundBelow(instance.get());
    const bool grounded = hit && hit->normal.y + 0.001f >= slope;
    instance->setInstanceOnGround(grounded);
    instance->setCurrentGroundTriangleIndex(grounded ? hit->triangleIndex : -1);
    if (grounded) ++mRenderData.rdNumberOfCollidingGroundTriangles;
    if (mPhysX.hasWallContact(instance.get(), slope)) {
      ++mRenderData.rdNumberOfCollidingTriangles;
      mModelInstCamData.micNodeEventCallbackFunction(instance, nodeEvent::instanceToLevelCollision);
    }
  }
  reactToInstanceCollisions();
}

void VkRenderer::reactToInstanceCollisions() {
  std::vector<std::shared_ptr<AssimpInstance>> instances = mModelInstCamData.micAssimpInstances;

  for (const auto& instancePairs : mModelInstCamData.micInstanceCollisions) {
    std::shared_ptr<AssimpInstance> firstInstance = instances.at(instancePairs.first);
    InstanceSettings firstInstSettings = firstInstance->getInstanceSettings();

    std::shared_ptr<AssimpInstance> secondInstance = instances.at(instancePairs.second);
    InstanceSettings secondInstSettings = secondInstance->getInstanceSettings();

    mModelInstCamData.micNodeEventCallbackFunction(firstInstance, nodeEvent::instanceToInstanceCollision);
    mModelInstCamData.micNodeEventCallbackFunction(secondInstance, nodeEvent::instanceToInstanceCollision);

    /* disable navigation if we collide with target */
    if (firstInstSettings.isNavigationEnabled && firstInstSettings.isPathTargetInstance == secondInstSettings.isInstanceIndexPosition) {
      firstInstance->setNavigationEnabled(false);
      firstInstance->setPathTargetInstanceId(-1);
      mModelInstCamData.micNodeEventCallbackFunction(firstInstance, nodeEvent::navTargetReached);
    }
    if (secondInstSettings.isNavigationEnabled && secondInstSettings.isPathTargetInstance == firstInstSettings.isInstanceIndexPosition) {
      secondInstance->setNavigationEnabled(false);
      secondInstance->setPathTargetInstanceId(-1);
      mModelInstCamData.micNodeEventCallbackFunction(secondInstance, nodeEvent::navTargetReached);
    }
  }
}

void VkRenderer::runComputeShaders(std::shared_ptr<AssimpModel> model, int numInstances,
    uint32_t modelOffset, uint32_t instanceOffset) {
  uint32_t numberOfBones = static_cast<uint32_t>(model->getBoneList().size());

  /* node transformation */
  if (model->hasHeadMovementAnimationsMapped()) {
    vkCmdBindPipeline(mRenderData.rdComputeCommandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE,
      mRenderData.rdAssimpComputeHeadMoveTransformPipeline);
  } else {
    vkCmdBindPipeline(mRenderData.rdComputeCommandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE,
      mRenderData.rdAssimpComputeTransformPipeline);
  }

  VkDescriptorSet &modelTransformDescriptorSet = model->getTransformDescriptorSet();
  std::vector<VkDescriptorSet> transformComputeSets = { mRenderData.rdAssimpComputeTransformDescriptorSet, modelTransformDescriptorSet };
  vkCmdBindDescriptorSets(mRenderData.rdComputeCommandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE,
    mRenderData.rdAssimpComputeTransformaPipelineLayout, 0, static_cast<uint32_t>(transformComputeSets.size()), transformComputeSets.data(), 0, 0);

  mUploadToUBOTimer.start();
  mComputeModelData.pkModelOffset = modelOffset;
  mComputeModelData.pkInstanceOffset = instanceOffset;
  vkCmdPushConstants(mRenderData.rdComputeCommandBuffer, mRenderData.rdAssimpComputeTransformaPipelineLayout,
    VK_SHADER_STAGE_COMPUTE_BIT, 0, static_cast<uint32_t>(sizeof(VkComputePushConstants)), &mComputeModelData);
  mRenderData.rdUploadToUBOTime += mUploadToUBOTimer.stop();

  vkCmdDispatch(mRenderData.rdComputeCommandBuffer, numberOfBones, static_cast<uint32_t>(std::ceil(numInstances / 32.0f)), 1);

  /* memroy barrier between the compute shaders
   * wait for TRS buffer to be written  */
  VkMemoryBarrier trsBufferBarrier{};
  trsBufferBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
  trsBufferBarrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
  trsBufferBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

  vkCmdPipelineBarrier(mRenderData.rdComputeCommandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1,
    &trsBufferBarrier, 0, nullptr, 0, nullptr);

  /* matrix multiplication */
  vkCmdBindPipeline(mRenderData.rdComputeCommandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE,
    mRenderData.rdAssimpComputeMatrixMultPipeline);

  VkDescriptorSet &modelMatrixMultDescriptorSet = model->getMatrixMultDescriptorSet();
  std::vector<VkDescriptorSet> matrixMultComputeSets =
    { mRenderData.rdAssimpComputeMatrixMultDescriptorSet, modelMatrixMultDescriptorSet };
  vkCmdBindDescriptorSets(mRenderData.rdComputeCommandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE,
    mRenderData.rdAssimpComputeMatrixMultPipelineLayout, 0, static_cast<uint32_t>(matrixMultComputeSets.size()), matrixMultComputeSets.data(), 0, 0);

  mUploadToUBOTimer.start();
  mComputeModelData.pkModelOffset = modelOffset;
  vkCmdPushConstants(mRenderData.rdComputeCommandBuffer, mRenderData.rdAssimpComputeMatrixMultPipelineLayout,
    VK_SHADER_STAGE_COMPUTE_BIT, 0, static_cast<uint32_t>(sizeof(VkComputePushConstants)), &mComputeModelData);
  mRenderData.rdUploadToUBOTime += mUploadToUBOTimer.stop();

  vkCmdDispatch(mRenderData.rdComputeCommandBuffer, numberOfBones, static_cast<uint32_t>(std::ceil(numInstances / 32.0f)), 1);

  /* memroy barrier after compute shader
   * wait for bone matrix buffer to be written  */
  VkMemoryBarrier boneMatrixBufferBarrier{};
  boneMatrixBufferBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
  boneMatrixBufferBarrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
  boneMatrixBufferBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

  vkCmdPipelineBarrier(mRenderData.rdComputeCommandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1,
    &boneMatrixBufferBarrier, 0, nullptr, 0, nullptr);
}

bool VkRenderer::runIKComputeShaders(std::shared_ptr<AssimpModel> model, int numInstances, uint32_t modelOffset) {
  uint32_t numberOfBones = static_cast<uint32_t>(model->getBoneList().size());

  /* upload changed TRS data of this model only */
  mUploadToUBOTimer.start();
  ShaderStorageBuffer::uploadSsboData(mRenderData, mIKTRSMatrixBuffer, mTRSData, modelOffset);
  mRenderData.rdUploadToUBOTime += mUploadToUBOTimer.stop();

  VkResult result = vkResetFences(mRenderData.rdVkbDevice.device, 1, &mRenderData.rdComputeFence);
  if (result != VK_SUCCESS) {
    Logger::log(1, "%s error: compute fence reset failed (error: %i)\n", __FUNCTION__, result);
    return false;
  }
  if (!CommandBuffer::reset(mRenderData.rdComputeCommandBuffer, 0)) {
    Logger::log(1, "%s error: failed to reset compute command buffer\n", __FUNCTION__);
    return false;
  }

  if (!CommandBuffer::beginSingleShot(mRenderData.rdComputeCommandBuffer)) {
    Logger::log(1, "%s error: failed to begin compute command buffer\n", __FUNCTION__);
    return false;
  }

  /* recalculate all TRS matrices */
  vkCmdBindPipeline(mRenderData.rdComputeCommandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE,
    mRenderData.rdAssimpComputeMatrixMultPipeline);

  VkDescriptorSet &modelMatrixMultDescriptorSet = model->getMatrixMultDescriptorSet();
  std::vector<VkDescriptorSet> matrixMultComputeSets =
    { mRenderData.rdAssimpComputeIKDescriptorSet, modelMatrixMultDescriptorSet };
  vkCmdBindDescriptorSets(mRenderData.rdComputeCommandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE,
    mRenderData.rdAssimpComputeMatrixMultPipelineLayout, 0, static_cast<uint32_t>(matrixMultComputeSets.size()), matrixMultComputeSets.data(), 0, 0);

  mUploadToUBOTimer.start();
  mComputeModelData.pkModelOffset = modelOffset;
  vkCmdPushConstants(mRenderData.rdComputeCommandBuffer, mRenderData.rdAssimpComputeMatrixMultPipelineLayout,
    VK_SHADER_STAGE_COMPUTE_BIT, 0, static_cast<uint32_t>(sizeof(VkComputePushConstants)), &mComputeModelData);
  mRenderData.rdUploadToUBOTime += mUploadToUBOTimer.stop();

  vkCmdDispatch(mRenderData.rdComputeCommandBuffer, numberOfBones, static_cast<uint32_t>(std::ceil(numInstances / 32.0f)), 1);

  /* memroy barrier after compute shader
   * wait for bone matrix buffer to be written  */
  VkMemoryBarrier boneMatrixBufferBarrier{};
  boneMatrixBufferBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
  boneMatrixBufferBarrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
  boneMatrixBufferBarrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;

  vkCmdPipelineBarrier(mRenderData.rdComputeCommandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
    VK_PIPELINE_STAGE_HOST_BIT, 0, 1,
     &boneMatrixBufferBarrier, 0, nullptr, 0, nullptr);

  if (!CommandBuffer::end(mRenderData.rdComputeCommandBuffer)) {
    Logger::log(1, "%s error: failed to end compute command buffer\n", __FUNCTION__);
    return false;
  }

  /* submit compute commands */
  VkSubmitInfo computeSubmitInfo{};
  computeSubmitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
  computeSubmitInfo.commandBufferCount = 1;
  computeSubmitInfo.pCommandBuffers = &mRenderData.rdComputeCommandBuffer;

  result = vkQueueSubmit(mRenderData.rdComputeQueue, 1, &computeSubmitInfo, mRenderData.rdComputeFence);
  if (result != VK_SUCCESS) {
    Logger::log(1, "%s error: failed to submit compute command buffer (%i)\n", __FUNCTION__, result);
    return false;
  };

  /* we must wait for the compute shaders to finish before we can read the data */
  result = vkWaitForFences(mRenderData.rdVkbDevice.device, 1, &mRenderData.rdComputeFence, VK_TRUE, UINT64_MAX);
  if (result != VK_SUCCESS) {
    Logger::log(1, "%s error: waiting for compute fence failed (error: %i)\n", __FUNCTION__, result);
    return false;
  }

  /* read (new) bone positions of this model only */
  mDownloadFromUBOTimer.start();
  mIKModelMatrices = ShaderStorageBuffer::getSsboDataMat4(mRenderData, mIKBoneMatrixBuffer,
    modelOffset, numInstances * numberOfBones);
  std::memcpy(mIKMatrices.data() + modelOffset, mIKModelMatrices.data(), numInstances * numberOfBones);
  mRenderData.rdDownloadFromUBOTime += mDownloadFromUBOTimer.stop();

  return true;
}

void VkRenderer::findInteractionInstances() {
  if (!mRenderData.rdInteraction) {
    return;
  }
  mRenderData.rdInteractionCandidates.clear();
/*
  if (mModelInstCamData.micSelectedInstance == 0) {
    return;
  }
*/
  // TEST
  const auto selectedIndex = mModelInstCamData.micSelectedInstance;
  auto& instances = mModelInstCamData.micAssimpInstances;

  if (selectedIndex == 0 || selectedIndex >= instances.size()) {
      return;
  }
  
  if (selectedIndex < 0 ||
      static_cast<std::size_t>(selectedIndex) >= instances.size()) {
      return;
  }
  
  std::shared_ptr<AssimpInstance> currentInstance = instances.at(selectedIndex);
  if (!currentInstance) {
      return;
  }

  //std::shared_ptr<AssimpInstance> currentInstance = mModelInstCamData.micAssimpInstances.at(mModelInstCamData.micSelectedInstance);
// ---------------------------------------------------------------------
  InstanceSettings curInstSettings = currentInstance->getInstanceSettings();

  /* query octree with a bounding box */
  glm::vec3 instancePos = curInstSettings.isWorldPosition;
  glm::vec3 querySize = glm::vec3(mRenderData.rdInteractionMaxRange);
  BoundingBox3D queryBox = BoundingBox3D(instancePos - querySize / 2.0f, querySize);

  std::set<int> queriedNearInstances = mOctree->query(queryBox);

  /* skip ourselve */
  queriedNearInstances.erase(curInstSettings.isInstanceIndexPosition);

  if (queriedNearInstances.empty()) {
    return;
  }

  std::set<int> nearInstances{};
  for (const auto& id : queriedNearInstances) {
    std::shared_ptr<AssimpInstance> instance = mModelInstCamData.micAssimpInstances.at(id);
    InstanceSettings instSettings = instance->getInstanceSettings();

    float distance = glm::length(instSettings.isWorldPosition - curInstSettings.isWorldPosition);
    if (distance > mRenderData.rdInteractionMinRange) {
      nearInstances.emplace(id);
    }
  }

  if (nearInstances.empty()) {
    return;
  }

  mRenderData.rdNumberOfInteractionCandidates = nearInstances.size();

  if (mRenderData.rdDrawInteractionAABBs == interactionDebugDraw::distance) {
    mRenderData.rdInteractionCandidates = nearInstances;
  }

  std::set<int> instancesFacingToUs{};
  for (const auto& id : nearInstances) {
    std::shared_ptr<AssimpInstance> instance = mModelInstCamData.micAssimpInstances.at(id);
    InstanceSettings instSettings = instance->getInstanceSettings();

    glm::vec3 distanceVector = glm::normalize(instSettings.isWorldPosition - curInstSettings.isWorldPosition);
    float angle = glm::degrees(glm::acos(glm::dot(currentInstance->get2DRotationVector(), distanceVector)));
    float instAngle = glm::degrees(glm::acos(glm::dot(instance->get2DRotationVector(), -distanceVector)));

    if (angle < mRenderData.rdInteractionFOV && instAngle < mRenderData.rdInteractionFOV)  {
      instancesFacingToUs.emplace(id);
    }
  }

  if (instancesFacingToUs.empty()) {
    return;
  }

  if (mRenderData.rdDrawInteractionAABBs == interactionDebugDraw::facingTowardsUs) {
    mRenderData.rdInteractionCandidates = instancesFacingToUs;
  }

  std::vector<std::pair<float, int>> sortedDistances;
  for (const auto& id : instancesFacingToUs) {
    std::shared_ptr<AssimpInstance> instance = mModelInstCamData.micAssimpInstances.at(id);
    InstanceSettings instSettings = instance->getInstanceSettings();

    float distance = glm::length(instSettings.isWorldPosition - curInstSettings.isWorldPosition);
    sortedDistances.emplace_back(std::make_pair(distance, id));
  }

  std::sort(sortedDistances.begin(), sortedDistances.end());
  mRenderData.rdInteractWithInstanceId = sortedDistances.begin()->second;

  if (mRenderData.rdDrawInteractionAABBs == interactionDebugDraw::nearestCandidate) {
    mRenderData.rdInteractionCandidates = { mRenderData.rdInteractWithInstanceId };
  }
}

void VkRenderer::drawInteractionDebug() {
  if (mModelInstCamData.micSelectedInstance == 0 || !mRenderData.rdInteraction) {
    return;
  }

  glm::vec4 aabbColor = glm::vec4(0.0f, 1.0f, 0.0f, 1.0f);

  VkLineMesh InteractionMesh;
  VkLineVertex vertex;
  vertex.color = aabbColor;

/* TEST */
  const auto selectedIndex = mModelInstCamData.micSelectedInstance;
  auto& instances = mModelInstCamData.micAssimpInstances;

  if (selectedIndex == 0 || selectedIndex >= instances.size()) {
      return;
  }
  
  if (selectedIndex < 0 ||
      static_cast<std::size_t>(selectedIndex) >= instances.size()) {
      return;
  }

  std::shared_ptr<AssimpInstance> instance = instances.at(selectedIndex);
  if (!instance) {
      return;
  }

  //std::shared_ptr<AssimpInstance> instance = mModelInstCamData.micAssimpInstances.at(mModelInstCamData.micSelectedInstance);
  //---------------------------------------------------------------------
  InstanceSettings instSettings = instance->getInstanceSettings();

  if (mRenderData.rdDrawInteractionRange) {
    glm::vec3 instancePos = instSettings.isWorldPosition;
    glm::vec2 instancePos2D = glm::vec2(instancePos.x, instancePos.z);

    glm::vec2 minQueryBoxTopLeft = glm::vec2(instancePos2D) - glm::vec2(mRenderData.rdInteractionMinRange / 2.0f);
    glm::vec2 minQueryBoxBottomRight = glm::vec2(instancePos2D) + glm::vec2(mRenderData.rdInteractionMinRange / 2.0f);

    glm::vec2 maxQueryBoxTopLeft = glm::vec2(instancePos2D) - glm::vec2(mRenderData.rdInteractionMaxRange / 2.0f);
    glm::vec2 maxQueryBoxBottomRight = glm::vec2(instancePos2D) + glm::vec2(mRenderData.rdInteractionMaxRange / 2.0f);

    /* min range */
    vertex.position = glm::vec3(minQueryBoxTopLeft.x, instancePos.y, minQueryBoxTopLeft.y);
    InteractionMesh.vertices.emplace_back(vertex);
    vertex.position = glm::vec3(minQueryBoxTopLeft.x, instancePos.y, minQueryBoxBottomRight.y);
    InteractionMesh.vertices.emplace_back(vertex);

    vertex.position = glm::vec3(minQueryBoxTopLeft.x, instancePos.y, minQueryBoxBottomRight.y);
    InteractionMesh.vertices.emplace_back(vertex);
    vertex.position = glm::vec3(minQueryBoxBottomRight.x, instancePos.y, minQueryBoxBottomRight.y);
    InteractionMesh.vertices.emplace_back(vertex);

    vertex.position = glm::vec3(minQueryBoxBottomRight.x, instancePos.y, minQueryBoxBottomRight.y);
    InteractionMesh.vertices.emplace_back(vertex);
    vertex.position = glm::vec3(minQueryBoxBottomRight.x, instancePos.y, minQueryBoxTopLeft.y);
    InteractionMesh.vertices.emplace_back(vertex);

    vertex.position = glm::vec3(minQueryBoxBottomRight.x, instancePos.y, minQueryBoxTopLeft.y);
    InteractionMesh.vertices.emplace_back(vertex);
    vertex.position = glm::vec3(minQueryBoxTopLeft.x, instancePos.y, minQueryBoxTopLeft.y);
    InteractionMesh.vertices.emplace_back(vertex);

    /* max range */
    vertex.position = glm::vec3(maxQueryBoxTopLeft.x, instancePos.y, maxQueryBoxTopLeft.y);
    InteractionMesh.vertices.emplace_back(vertex);
    vertex.position = glm::vec3(maxQueryBoxTopLeft.x, instancePos.y, maxQueryBoxBottomRight.y);
    InteractionMesh.vertices.emplace_back(vertex);

    vertex.position = glm::vec3(maxQueryBoxTopLeft.x, instancePos.y, maxQueryBoxBottomRight.y);
    InteractionMesh.vertices.emplace_back(vertex);
    vertex.position = glm::vec3(maxQueryBoxBottomRight.x, instancePos.y, maxQueryBoxBottomRight.y);
    InteractionMesh.vertices.emplace_back(vertex);

    vertex.position = glm::vec3(maxQueryBoxBottomRight.x, instancePos.y, maxQueryBoxBottomRight.y);
    InteractionMesh.vertices.emplace_back(vertex);
    vertex.position = glm::vec3(maxQueryBoxBottomRight.x, instancePos.y, maxQueryBoxTopLeft.y);
    InteractionMesh.vertices.emplace_back(vertex);

    vertex.position = glm::vec3(maxQueryBoxBottomRight.x, instancePos.y, maxQueryBoxTopLeft.y);
    InteractionMesh.vertices.emplace_back(vertex);
    vertex.position = glm::vec3(maxQueryBoxTopLeft.x, instancePos.y, maxQueryBoxTopLeft.y);
    InteractionMesh.vertices.emplace_back(vertex);
  }

  /* draw FOV lines */
  if (mRenderData.rdDrawInteractionFOV) {
    std::set<int> drawFOVLines = mRenderData.rdInteractionCandidates;
    drawFOVLines.emplace(instSettings.isInstanceIndexPosition);

    for (const auto id : drawFOVLines) {
      std::shared_ptr<AssimpInstance> fovInstance = mModelInstCamData.micAssimpInstances.at(id);
      InstanceSettings fovInstSettings = fovInstance->getInstanceSettings();

      vertex.position = fovInstSettings.isWorldPosition;
      InteractionMesh.vertices.emplace_back(vertex);

      float minAngle = fovInstSettings.isWorldRotation.y - mRenderData.rdInteractionFOV;
      if (minAngle < -180.0f) {
        minAngle += 360.0f;
      }
      if (minAngle > 180.0f) {
        minAngle -= 360.0f;
      }
      float sinRot = std::sin(glm::radians(minAngle));
      float cosRot = std::cos(glm::radians(minAngle));
      vertex.position = fovInstSettings.isWorldPosition + glm::normalize(glm::vec3(sinRot, 0.0f, cosRot)) * 3.0f;
      InteractionMesh.vertices.emplace_back(vertex);

      vertex.position = fovInstSettings.isWorldPosition;
      InteractionMesh.vertices.emplace_back(vertex);

      float maxAngle = fovInstSettings.isWorldRotation.y + mRenderData.rdInteractionFOV;
      if (maxAngle < -180.0f) {
        maxAngle += 360.0f;
      }
      if (maxAngle > 180.0f) {
        maxAngle -= 360.0f;
      }
      sinRot = std::sin(glm::radians(maxAngle));
      cosRot = std::cos(glm::radians(maxAngle));
      vertex.position = fovInstSettings.isWorldPosition + glm::normalize(glm::vec3(sinRot, 0.0f, cosRot)) * 3.0f;
      InteractionMesh.vertices.emplace_back(vertex);
    }
  }

  mLineIndexCount += InteractionMesh.vertices.size();
  mLineMesh->vertices.insert(mLineMesh->vertices.end(), InteractionMesh.vertices.begin(), InteractionMesh.vertices.end());

  /* draw instance AABBs */
  if (mRenderData.rdInteractionCandidates.empty()) {
    return;
  }

  std::vector<std::shared_ptr<AssimpInstance>> instancesToDraw{};
  for (const int id : mRenderData.rdInteractionCandidates) {
    instancesToDraw.emplace_back(mModelInstCamData.micAssimpInstances.at(id));
  }

  drawAABBs(instancesToDraw, aabbColor);
}

void VkRenderer::drawAABBs(std::vector<std::shared_ptr<AssimpInstance>> instances, glm::vec4 aabbColor) {
  std::shared_ptr<VkLineMesh> aabbLineMesh = nullptr;;

  mAABBMesh->vertices.clear();
  AABB instanceAABB;
  mAABBMesh->vertices.resize(instances.size() * instanceAABB.getAABBLines(aabbColor)->vertices.size());

  for (size_t i = 0; i < instances.size(); ++i) {

    /* skip null instance */
    if (instances.at(i)->getInstanceIndexPosition() == 0) {
      continue;
    }

    std::shared_ptr<AssimpModel> model = instances.at(i)->getModel();

    instanceAABB = model->getVisualBounds(instances.at(i)->getWorldTransformMatrix());
    aabbLineMesh = instanceAABB.getAABBLines(aabbColor);

    if (aabbLineMesh) {
      std::copy(aabbLineMesh->vertices.begin(), aabbLineMesh->vertices.end(),
        mAABBMesh->vertices.begin() + i * aabbLineMesh->vertices.size());
    }
  }

  mLineIndexCount += mAABBMesh->vertices.size();
  mLineMesh->vertices.insert(mLineMesh->vertices.end(), mAABBMesh->vertices.begin(), mAABBMesh->vertices.end());
}

void VkRenderer::resetLevelData() {
  mScriptNavigation.reset();
  mRenderData.rdWorldStartPos = mRenderData.rdDefaultWorldStartPos;
  mRenderData.rdWorldSize = mRenderData.rdDefaultWorldSize;

  mWorldBoundaries = std::make_shared<BoundingBox3D>(mRenderData.rdDefaultWorldStartPos, mRenderData.rdDefaultWorldSize);
  mRenderData.rdWorldStartPos = mWorldBoundaries->getFrontTopLeft();
  mRenderData.rdWorldSize = mWorldBoundaries->getSize();
  initOctree(mRenderData.rdOctreeThreshold, mRenderData.rdOctreeMaxDepth);
  initTriangleOctree(mRenderData.rdLevelOctreeThreshold, mRenderData.rdLevelOctreeMaxDepth);

  mRenderData.rdDrawLevelWireframe = false;
  mRenderData.rdDrawLevelWireframeMiniMap = false;
  mRenderData.rdDrawLevelOctree = false;
  mRenderData.rdEnablePhysXGravity = false;

  mRenderData.rdMaxLevelGroundSlopeAngle = 0.0f;
  mRenderData.rdLevelOctreeThreshold = 10;
  mRenderData.rdLevelOctreeMaxDepth = 5;

  mRenderData.rdEnableFeetIK = false;
  mRenderData.rdDrawIKDebugLines = false;

  mRenderData.rdDrawNeighborTriangles = false;
  mRenderData.rdDrawGroundTriangles = false;
  mRenderData.rdDrawPhysXContactTriangles = false;
  mRenderData.rdDrawInstancePaths = false;

  mRenderData.rdEnableNavigation = false;

  mRenderData.rdFogDensity = 0.0f;

  mRenderData.rdLightSourceAngleEastWest = 40.0f;
  mRenderData.rdLightSourceAngleNorthSouth = 40.0f;
  mRenderData.rdLightSourceColor = glm::vec3(1.0f);
  mRenderData.rdLightSourceIntensity = 1.0f;

  mRenderData.rdEnableTimeOfDay = false;
  mRenderData.rdTimeOfDay = 720.0f;
  mRenderData.rdTimeScaleFactor = 10.0f;
  mRenderData.rdTimeOfDayPreset = timeOfDay::fullLight;

  /* add loaded levels to pending delete list */
  for (const auto& level : mModelInstCamData.micLevels) {
    if (level && (level->getTriangleCount() > 0)) {
      mModelInstCamData.micPendingDeleteAssimpLevels.insert(level);
    }
  }

  mModelInstCamData.micLevels.erase(mModelInstCamData.micLevels.begin(), mModelInstCamData.micLevels.end());

  /* re-add null level */
  addNullLevel();

  mModelInstCamData.micSelectedLevel = 0;

}

void VkRenderer::drawPhysXContactTriangles() {
#ifdef GAMEENGINE_PHYSX
  if (!mRenderData.rdDrawPhysXContactTriangles) return;

  const auto triangles = mPhysX.getContactTriangles();
  if (triangles.empty()) return;

  VkLineMesh mesh;
  mesh.vertices.reserve(triangles.size() * 6);
  const glm::vec3 red(1.0f, 0.0f, 0.0f);
  for (const auto& triangle : triangles) {
    // Like the level wireframe, lift the edges slightly above the surface.
    const auto normal = glm::cross(triangle[1] - triangle[0], triangle[2] - triangle[0]);
    const float normalLength = glm::length(normal);
    const auto surfaceOffset = normalLength > 0.0f ? (normal / normalLength) * 0.01f : glm::vec3(0.0f);
    for (std::size_t edge = 0; edge < triangle.size(); ++edge) {
      mesh.vertices.emplace_back(triangle[edge] + surfaceOffset, red);
      mesh.vertices.emplace_back(triangle[(edge + 1) % triangle.size()] + surfaceOffset, red);
    }
  }
  const auto vertexCount = static_cast<uint32_t>(mesh.vertices.size());
  if (!VertexBuffer::uploadData(mRenderData, mPhysXContactTriangleVertexBuffer, std::move(mesh))) return;

  const auto command = mRenderData.rdLineCommandBuffer;
  vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, mRenderData.rdPhysXContactTrianglePipeline);
  vkCmdSetLineWidth(command, 3.0f);
  vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, mRenderData.rdLinePipelineLayout,
      0, 1, &mRenderData.rdLineDescriptorSet, 0, nullptr);
  const VkDeviceSize offset = 0;
  vkCmdBindVertexBuffers(command, 0, 1, &mPhysXContactTriangleVertexBuffer.buffer, &offset);
  vkCmdDraw(command, vertexCount, 1, 0, 0);
#endif
}

void VkRenderer::drawPhysXColliderPreview() {
  if (mRenderData.rdApplicationMode == appMode::play) {
    return;
  }
#ifdef GAMEENGINE_PHYSX
  const auto& preview = mRenderData.rdPhysXPreviewOptions;
  const bool collisionOnly = preview.scope == PhysXPreviewScope::colliding;
  mRenderData.rdPhysXPreviewOverlapPairs = 0;
  if (!preview.any() && !collisionOnly) {
    return;
  }

  std::set<int> modelContacts;
  for (const auto& [first, second] : mModelInstCamData.micInstanceCollisions) {
    modelContacts.insert(first);
    modelContacts.insert(second);
  }

  const auto& instances = mModelInstCamData.micAssimpInstances;
  const auto overlaps = PhysXBoundaryModel::findPreviewOverlaps(instances, preview, collisionOnly);
  mRenderData.rdPhysXPreviewOverlapPairs = overlaps.pairCount;

  mPhysXBoundaryMesh.vertices.clear();
  const auto appendInstance = [&](const std::shared_ptr<AssimpInstance>& instance) {
    if (!instance || instance->getInstanceIndexPosition() <= 0) {
      return;
    }
    const auto model = instance->getModel();
    if (!model) {
      return;
    }
    const auto id = instance->getInstanceIndexPosition();
    const auto shapeHits = overlaps.shapesByInstance.find(id);
    const auto& physics = model->getPhysXSettings();
    const bool simulationContact = physics.hasSimulationShape() &&
        (modelContacts.contains(id) || mPhysX.hasLevelContact(instance.get()));
    const auto settings = instance->getInstanceSettings();
    const auto rotation = physics.colliderRotation(settings.isWorldRotation);
    const auto& modelSettings = model->getModelSettings();
    const auto scale = PhysXBoundaryModel::getScale(settings.isScale);
    const auto boundaries = PhysXBoundaryModel::getPreviewBoundaries(modelSettings, preview, collisionOnly);
    for (std::size_t index = 0; index < boundaries.size(); ++index) {
      auto [boundary, color, worldAligned] = boundaries[index];
      const bool colliding = (shapeHits != overlaps.shapesByInstance.end() && shapeHits->second.contains(index)) ||
          (!worldAligned && boundary.shape == physics.collider && simulationContact);
      if (collisionOnly && !colliding) continue;

      auto previewRotation = rotation;
      if (worldAligned) {
        boundary = PhysXBoundaryModel::makeWorldAlignedBox(boundary, rotation);
        previewRotation = glm::vec3(0.0f);
      }
      const auto mesh = mPhysXBoundaryModel.createMesh(boundary, settings.isWorldPosition, previewRotation, scale,
          colliding ? PhysXPreviewOptions::contactColor : color);
      mPhysXBoundaryMesh.vertices.insert(mPhysXBoundaryMesh.vertices.end(), mesh.vertices.begin(), mesh.vertices.end());
    }
  };

  switch (preview.scope) {
    case PhysXPreviewScope::all:
      for (const auto& instance : instances) {
        appendInstance(instance);
      }
      break;
    case PhysXPreviewScope::selected: {
      // Hierarchy selection is independent of the editor's highlight setting.
      const int selection = gameObjectHierarchy.selectedIndex;
      if (selection >= 0 && static_cast<size_t>(selection) < gameObjectHierarchy.gameObjects.size()) {
        const auto& instance = gameObjectHierarchy.gameObjects[selection].instance;
        if (std::find(instances.begin(), instances.end(), instance) != instances.end()) {
          appendInstance(instance);
        }
      }
      break;
    }
    case PhysXPreviewScope::colliding:
      for (const auto& instance : instances) {
        if (instance && (overlaps.shapesByInstance.contains(instance->getInstanceIndexPosition()) ||
                         modelContacts.contains(instance->getInstanceIndexPosition()) || mPhysX.hasLevelContact(instance.get()))) {
          appendInstance(instance);
        }
      }
      break;
  }

  if (mPhysXBoundaryMesh.vertices.empty() ||
      !VertexBuffer::uploadData(mRenderData, mPhysXBoundaryVertexBuffer, mPhysXBoundaryMesh)) {
    return;
  }

  const auto command = mRenderData.rdLineCommandBuffer;
  // A collision wireframe can be inside the model mesh. Draw it without scene depth in this mode.
  const VkPipeline pipeline = collisionOnly ? mRenderData.rdPhysXOverlayPipeline : mRenderData.rdLinePipeline;
  vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
  vkCmdSetLineWidth(command, 3.0f);
  vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, mRenderData.rdLinePipelineLayout,
      0, 1, &mRenderData.rdLineDescriptorSet, 0, nullptr);
  const VkDeviceSize offset = 0;
  vkCmdBindVertexBuffers(command, 0, 1, &mPhysXBoundaryVertexBuffer.buffer, &offset);
  vkCmdDraw(command, static_cast<uint32_t>(mPhysXBoundaryMesh.vertices.size()), 1, 0, 0);
#endif
}

const AudioSurface* VkRenderer::audioSurfaceAt(int face) const {
  if (face < 0) return nullptr;
  const auto& materials = mActivePlayLevels ? mActivePlayLevels->audioFaces : mAudioFaceMaterials;
  const auto found = std::upper_bound(materials.begin(), materials.end(), static_cast<std::size_t>(face),
      [](std::size_t triangle, const AudioFaceRange& range) { return triangle < range.endFace; });
  if (found != materials.end()) {
    if (const auto level = found->level.lock()) return level->getAudioSurface(found->material);
  }
  return nullptr;
}

void VkRenderer::appendAudioSurfacePreview(VkLineMesh& lines) {
  const int selected = levelHierarchy.selectedIndex;
  if (selected < 0 || static_cast<std::size_t>(selected) >= levelHierarchy.levels.size()) return;
  const auto& level = levelHierarchy.levels[selected].level;
  if (!level) return;
  const auto transform = level->getWorldTransformMatrix();
  const auto& meshes = level->getLevelMeshes();
  constexpr std::size_t vertexLimit = 300000;
  for (std::size_t index = 0; index < meshes.size(); ++index) {
    const auto* surface = level->getAudioSurface(level->getMeshMaterial(index));
    if (!surface) continue;
    const auto& mesh = meshes[index];
    for (std::size_t i = 0; i + 2 < mesh.indices.size() && lines.vertices.size() < vertexLimit; i += 3) {
      for (std::size_t j = 0; j < 3; ++j) {
        for (auto k : {j, (j + 1) % 3}) {
          const auto pos = glm::vec3(transform * glm::vec4(glm::vec3(mesh.vertices[mesh.indices[i + k]].position), 1));
          lines.vertices.emplace_back(pos, surface->color);
        }
      }
    }
  }
}

void VkRenderer::drawAudioPreview() {
  if (mRenderData.rdApplicationMode != appMode::edit) return;
  VkLineMesh lines;
  const int selection = gameObjectHierarchy.selectedIndex;
  if (mRenderData.rdDrawAudioRanges && selection >= 0 && static_cast<std::size_t>(selection) < gameObjectHierarchy.gameObjects.size()) {
    const auto& instance = gameObjectHierarchy.gameObjects[selection].instance;
    if (instance) {
      for (const auto& [name, source] : instance->getAudioSources()) {
        if (!source.isSpatial()) continue;
        const auto center = instance->getWorldPosition() + source.offset;
        const auto appendRange = [&](float radius, glm::vec3 color) {
          if (!std::isfinite(radius) || radius <= 0.0f) return;
          constexpr int segments = 48;
          for (int axis = 0; axis < 3; ++axis) {
            for (int i = 0; i < segments; ++i) {
              for (int end : {i, i + 1}) {
                const float angle = 6.283185307f * end / segments;
                auto pos = center;
                pos[(axis + 1) % 3] += radius * std::cos(angle);
                pos[(axis + 2) % 3] += radius * std::sin(angle);
                lines.vertices.emplace_back(pos, color);
              }
            }
          }
        };
        const float minimum = std::isfinite(source.minDistance) ? std::clamp(source.minDistance, 0.1f, 9999.0f) : 1.0f;
        const float maximum = std::isfinite(source.maxDistance) ? std::clamp(source.maxDistance, minimum + 0.1f, 10000.0f) :
            std::max(minimum + 0.1f, 50.0f);
        appendRange(minimum, {0.15f, 1.0f, 0.35f});
        appendRange(maximum, {1.0f, 0.55f, 0.15f});
      }
    }
  }
  if (mRenderData.rdDrawAudioSurfaces) appendAudioSurfacePreview(lines);
  const auto count = static_cast<uint32_t>(lines.vertices.size());
  if (!count || !VertexBuffer::uploadData(mRenderData, mAudioPreviewBuffer, std::move(lines))) return;
  const auto command = mRenderData.rdLineCommandBuffer;
  const auto pipeline = mRenderData.rdPhysXOverlayPipeline ? mRenderData.rdPhysXOverlayPipeline : mRenderData.rdLinePipeline;
  vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
  vkCmdSetLineWidth(command, 1.0f);
  vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, mRenderData.rdLinePipelineLayout,
      0, 1, &mRenderData.rdLineDescriptorSet, 0, nullptr);
  const VkDeviceSize offset = 0;
  vkCmdBindVertexBuffers(command, 0, 1, &mAudioPreviewBuffer.buffer, &offset);
  vkCmdDraw(command, count, 1, 0, 0);
}

bool VkRenderer::draw(float deltaTime) {
  if (!mApplicationRunning) return false;
  if (mMouseMove && (!glfwGetWindowAttrib(mRenderData.rdWindow, GLFW_FOCUSED) ||
      glfwGetMouseButton(mRenderData.rdWindow, GLFW_MOUSE_BUTTON_MIDDLE) != GLFW_PRESS)) {
    finishEditorPoseEdit();
    checkMouseEnable();
  }
  if (mPlayAfterScriptBuild) mProjectScripts.PumpBuild(true, true);
  mProjectScripts.Update(mRenderData.rdApplicationMode == appMode::edit);
  inspectorWindow.pumpScriptAttachment();
  if (mPlayAfterScriptBuild && !mProjectScripts.IsCompiling()) {
    mPlayAfterScriptBuild = false;
    if (mProjectScripts.State() == scripting::BuildState::BuildSuccessful) setAppMode(appMode::play, true);
    if (mStandaloneGame && mRenderData.rdApplicationMode != appMode::play) return false;
  }

  /* no update on zero diff */
  if (deltaTime == 0.0f) {
    return true;
  }
  if (mFirstPlayFrame && mRenderData.rdApplicationMode == appMode::play) {
    // The F8 event may have compiled the project during the previous event poll.
    deltaTime = std::min(deltaTime, 1.0f / 60.0f);
    mFirstPlayFrame = false;
  }

  userInterface.thinkingWindowPos = ImVec2(mRenderData.rdVkbSwapchain.extent.width / 2 - 125, mRenderData.rdVkbSwapchain.extent.height / 2 - 50);

  mRenderData.rdFrameTime = mFrameTimer.stop();
  mFrameTimer.start();

  /* reset timers and other values */
  mRenderData.rdMatricesSize = 0;
  mRenderData.rdUploadToUBOTime = 0.0f;
  mRenderData.rdUploadToVBOTime = 0.0f;
  mRenderData.rdDownloadFromUBOTime = 0.0f;
  mRenderData.rdMatrixGenerateTime = 0.0f;
  mRenderData.rdUIGenerateTime = 0.0f;
  mRenderData.rdNumberOfCollisions = 0;
  mRenderData.rdNumberOfTriggerOverlaps = 0;
  mRenderData.rdPhysXPreviewTime = 0.0f;
  mRenderData.rdPhysXStepTime = 0.0f;
  mRenderData.rdBehaviorTime = 0.0f;
  mRenderData.rdInteractionTime = 0.0f;
  mRenderData.rdNumberOfInteractionCandidates = 0;
  mRenderData.rdInteractWithInstanceId = 0;
  mRenderData.rdFaceAnimTime = 0.0f;
  mRenderData.rdNumberOfCollidingTriangles = 0;
  mRenderData.rdNumberOfCollidingGroundTriangles = 0;
  mRenderData.rdIKTime = 0.0f;
  mRenderData.rdPathFindingTime = 0.0f;
  mRenderData.rdLevelGroundNeighborUpdateTime = 0.0f;

  /* wait for both fences before getting the new framebuffer image */
  std::vector<VkFence> waitFences = { mRenderData.rdComputeFence, mRenderData.rdRenderFence };
  VkResult result = vkWaitForFences(mRenderData.rdVkbDevice.device,
    static_cast<uint32_t>(waitFences.size()), waitFences.data(), VK_TRUE, UINT64_MAX);
  if (result != VK_SUCCESS) {
    Logger::log(1, "%s error: waiting for fences failed (error: %i)\n", __FUNCTION__, result);
    return false;
  }

  if (auto request = std::exchange(mEditorPrefabRequest, {}); request && mRenderData.rdApplicationMode == appMode::edit &&
      request->projectRevision == mProjectScripts.ProjectRevision() && request->sceneRevision == mModelInstCamData.micSceneRevision) {
    auto& status = mModelInstCamData.micEditorPrefabStatus;
    const bool placed = instantiateEditorPrefab(request->reference, request->position);
    mModelInstCamData.micEditorPrefabFailed = !placed;
    if (placed) status = "Placed " + request->reference;
    else {
      if (status.empty()) status = "Cannot place " + request->reference + ": check the prefab file and its model/audio assets.";
      Logger::log(1, "Prefab: cannot instantiate '%s': %s\n", request->reference.c_str(), status.c_str());
    }
  }
  flushEditorPrefabLinkEdit();
  releaseRetiredPlayLevels();
  for (auto& skybox : mRetiredSkyboxes) Texture::cleanup(mRenderData, skybox);
  mRetiredSkyboxes.clear();

  uint32_t imageIndex = 0;
  result = vkAcquireNextImageKHR(mRenderData.rdVkbDevice.device,
      mRenderData.rdVkbSwapchain.swapchain,
      UINT64_MAX,
      mRenderData.rdPresentSemaphore,
      VK_NULL_HANDLE,
      &imageIndex);

  if (result == VK_ERROR_OUT_OF_DATE_KHR) {
    return recreateSwapchain();
  } else {
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
      Logger::log(1, "%s error: failed to acquire swapchain image. Error is '%i'\n", __FUNCTION__, result);
      return false;
    }
  }

  const bool playing = mRenderData.rdApplicationMode == appMode::play;
  const bool changedScene = playing && mScriptRuntime.FlushSceneChange();
  const float gameplayDelta = playing ? mScriptRuntime.BeginFrame(deltaTime) : deltaTime;
  const bool gameplayPaused = playing && mScriptRuntime.IsPaused();
  if (mRenderData.rdEnableTimeOfDay) {
    mRenderData.rdTimeOfDay += gameplayDelta * mRenderData.rdTimeScaleFactor;
    if (mRenderData.rdTimeOfDay > mRenderData.rdLengthOfDay) {
      mRenderData.rdTimeOfDay -= mRenderData.rdLengthOfDay;
    }
  }

  // Commit queued mutations only here: fences are complete and per-instance renderer buffers are not sized yet.
  if (playing && !changedScene && mScriptRuntime.FlushCommands()) {
    // Refresh membership before the next ScriptContext queries; do not simulate here.
    mPhysX.update(mModelInstCamData.micAssimpInstances, 0.0f, true, mRenderData.rdEnablePhysXGravity);
  }

  /* calculate the size of the lookup matrix buffer over all animated instances */
  size_t boneMatrixBufferSize = 0;
  size_t lookupBufferSize = 0;
  for (const auto& model : mModelInstCamData.micModelList) {
    size_t numberOfInstances = mModelInstCamData.micAssimpInstancesPerModel[model->getModelFileName()].size();
    if (numberOfInstances > 0 && model->getTriangleCount() > 0) {

      /* animated models */
      if (model->hasAnimations() && !model->getBoneList().empty()) {
        size_t numberOfBones = model->getBoneList().size();

        /* buffer size must always be a multiple of "local_size_y" instances to avoid undefined behavior */
        boneMatrixBufferSize += numberOfBones * ((numberOfInstances - 1) / 32 + 1) * 32;
        lookupBufferSize += numberOfInstances;
      }
    }
  }

  /* clear and resize world pos matrices */
  mWorldPosMatrices.clear();
  mWorldPosMatrices.resize(mModelInstCamData.micAssimpInstances.size());
  mPerInstanceAnimData.clear();
  mPerInstanceAnimData.resize(lookupBufferSize);
  mInstanceAppearance.clear();
  mInstanceAppearance.resize(mModelInstCamData.micAssimpInstances.size());
  mFaceAnimPerInstanceData.clear();
  mFaceAnimPerInstanceData.resize(mModelInstCamData.micAssimpInstances.size());

  /* save the selected instance for color highlight */
  std::shared_ptr<AssimpInstance> currentSelectedInstance = nullptr;
  if (mRenderData.rdApplicationMode == appMode::edit) {
    if (mRenderData.rdHighlightSelectedInstance) {
      currentSelectedInstance = mModelInstCamData.micAssimpInstances.at(mModelInstCamData.micSelectedInstance);
      mRenderData.rdSelectedInstanceHighlightValue += deltaTime * 4.0f;
      if (mRenderData.rdSelectedInstanceHighlightValue > 2.0f) {
        mRenderData.rdSelectedInstanceHighlightValue = 0.1f;
      }
    }
  }

  auto cam = activeRenderCamera();
  if (!cam) return false;
  const bool simulating = mRenderData.rdApplicationMode != appMode::edit;
  const auto controlled = simulating ? resolveMovementInstance() : nullptr;
  updateControlledInstance(controlled);
  if (!playing && simulating && cam->getCameraType() == cameraType::thirdPerson_editMode) cam->setCameraType(cameraType::thirdPerson);

  int firstPersonCamWorldPos = -1;
  int firstPersonCamBoneMatrixPos = -1;

  /* we need to track the presence of animated models too */
  bool animatedModelLoaded = false;

  size_t instanceToStore = 0;
  size_t animatedInstancesToStore = 0;
  size_t animatedInstancesLookupToStore = 0;

  mLevelGroundNeighborsMesh->vertices.clear();
  mInstancePathMesh->vertices.clear();

  mOctree->clear();

  if (mRenderData.rdApplicationMode != appMode::edit && !gameplayPaused) {
    handleMovementKeys(gameplayDelta);
    for (const auto& instance : mModelInstCamData.micAssimpInstances) {
      if (!instance || instance->scriptParented || instance->scriptKinematicPose || instance->scriptNavigationOwned || instance->getInstanceIndexPosition() <= 0 || !instance->getModel()) continue;
      const auto live = mPhysX.getScriptBodyState(*instance);
      const auto type = instance->getModel()->getPhysXSettings().simulationBodyType();
      if (live ? live->kinematic : (type == PhysicsBodyType::none || type == PhysicsBodyType::kinematicBody)) {
        instance->updateInstanceSpeed(gameplayDelta);
        instance->updateInstancePosition(gameplayDelta);
      }
    }
  }
  if (mRenderData.rdApplicationMode == appMode::play) {
    sampleScriptInput();
    mScriptRuntime.SetInput(mScriptInput);
    mScriptInput.pressed.clear(); mScriptInput.released.clear();
    mScriptRuntime.TickFrame();
  }

  mPhysXStepTimer.start();
  if (!gameplayPaused) {
    mPhysX.update(mModelInstCamData.micAssimpInstances, gameplayDelta,
                  mRenderData.rdApplicationMode != appMode::edit, mRenderData.rdEnablePhysXGravity,
                  [this, playing](float step) { if (playing) mScriptRuntime.StepNavigation(step); });
    updatePhysXContacts();
  }
  if (playing && !gameplayPaused) {
    std::set<std::tuple<scripting::GameObjectId, scripting::GameObjectId, bool>> contacts;
    const auto id = [this](int index) {
      const auto& instances = mModelInstCamData.micAssimpInstances;
      return index > 0 && static_cast<std::size_t>(index) < instances.size() ? mScriptRuntime.FindOwner(instances[index].get()) : scripting::GameObjectId{};
    };
    for (const auto& [a,b] : mPhysX.getInstanceContacts()) {
      const auto first = id(a), second = id(b);
      const auto ids = std::minmax(first, second);
      if (ids.first && ids.second) contacts.emplace(ids.first, ids.second, false);
    }
    for (const auto& [a,b] : mPhysX.getTriggerOverlaps()) if (const auto trigger = id(a)) contacts.emplace(trigger, id(b), true);
    for (const auto& instance : mModelInstCamData.micAssimpInstances) {
      if (instance && mPhysX.hasLevelContact(instance.get())) {
        if (const auto self = mScriptRuntime.FindOwner(instance.get())) contacts.emplace(self, scripting::GameObjectId{}, false);
      }
    }
    mScriptRuntime.DispatchContacts(contacts);
    scripting::DispatchScriptPhysicsContacts(mPhysX, mScriptRuntime);
    mScriptRuntime.DispatchEvents();
    mScriptRuntime.DispatchTimers();
  } else if (!playing) {
    // View mode can simulate too, but must not accumulate undelivered script events.
    mPhysX.takeScriptContacts();
  }
  if (playing) mScriptRuntime.DispatchUIEvents(); // Pause menus must receive clicks while paused.
  mRenderData.rdPhysXStepTime += mPhysXStepTimer.stop();

  if (playing && !gameplayPaused) {
    // Snapshot markers after advancing the CPU timelines, then invoke scripts outside scene iteration.
    std::vector<std::pair<scripting::GameObjectId, scripting::ScriptAnimationEvent>> reports;
    std::vector<scripting::ScriptAnimationEvent> crossed;
    constexpr std::size_t maxReports = 4096;
    for (const auto& instance : mModelInstCamData.micAssimpInstances) {
      if (!instance || instance->scriptInactive) continue;
      const auto model = instance->getModel();
      if (!model || !model->hasAnimations() || model->getBoneList().empty()) continue;
      const auto owner = mScriptRuntime.FindOwner(instance.get());
      if (!owner) continue;
      crossed.clear();
      instance->updateAnimation(gameplayDelta, reports.size() < maxReports ? &crossed : nullptr);
      for (auto& event : crossed) {
        if (reports.size() == maxReports) break;
        reports.emplace_back(owner, std::move(event));
      }
    }
    for (const auto& [owner, event] : reports) mScriptRuntime.DispatchAnimationEvent(owner, event);
    mScriptRuntime.DispatchLateUpdate();
  }

  // Commit the active view after scripts/contacts/timers/animation events, before looking up first-person bones.
  cam = activeRenderCamera();
  if (!cam) return false;
  if (const auto previous = mRuntimeFollowCamera.lock(); previous && previous != cam) previous->setRuntimeFollowTarget(nullptr);
  const CameraSettings camSettings = cam->getCameraSettings();
  if (playing) {
    mPlayCameras.ResolveTarget(controlled, [this](const AssimpInstance* target) {
      return !target->scriptInactive && bool(mScriptRuntime.FindOwner(target));
    });
  } else {
    const auto type = camSettings.csCamType;
    const bool following = type == cameraType::thirdPerson || type == cameraType::firstPerson || type == cameraType::stationaryFollowing;
    cam->setRuntimeFollowTarget(following ? controlled : nullptr);
  }
  mRuntimeFollowCamera = cam;
  const auto cameraTarget = cam->getActiveFollowTarget();

  for (const auto& model : mModelInstCamData.micModelList) {
    size_t numberOfInstances = mModelInstCamData.micAssimpInstancesPerModel[model->getModelFileName()].size();
    std::vector<std::shared_ptr<AssimpInstance>> instances = mModelInstCamData.micAssimpInstancesPerModel[model->getModelFileName()];
    if (numberOfInstances > 0 && model->getTriangleCount() > 0) {

      /* animated models */
      if (model->hasAnimations() && !model->getBoneList().empty()) {
        size_t numberOfBones = model->getBoneList().size();
        ModelSettings modSettings = model->getModelSettings();

        animatedModelLoaded = true;

        mMatrixGenerateTimer.start();

        for (unsigned int i = 0; i < numberOfInstances; ++i) {
          InstanceSettings instSettings = instances.at(i)->getInstanceSettings();

          /* animations */
          PerInstanceAnimData animData{};
          animData.firstAnimClipNum = instSettings.isFirstAnimClipNr;
          animData.secondAnimClipNum = instSettings.isSecondAnimClipNr;
          animData.firstClipReplayTimestamp = instSettings.isFirstClipAnimPlayTimePos;
          animData.secondClipReplayTimestamp = instSettings.isSecondClipAnimPlayTimePos;
          animData.blendFactor = instSettings.isAnimBlendFactor;

          if (model->hasHeadMovementAnimationsMapped()) {
            if (instSettings.isHeadLeftRightMove > 0.0f) {
              animData.headLeftRightAnimClipNum = modSettings.msHeadMoveClipMappings[headMoveDirection::left];
            } else {
              animData.headLeftRightAnimClipNum = modSettings.msHeadMoveClipMappings[headMoveDirection::right];
            }
            if (instSettings.isHeadUpDownMove > 0.0f) {
              animData.headUpDownAnimClipNum = modSettings.msHeadMoveClipMappings[headMoveDirection::up];
            } else {
              animData.headUpDownAnimClipNum = modSettings.msHeadMoveClipMappings[headMoveDirection::down];
            }
            animData.headLeftRightReplayTimestamp = std::fabs(instSettings.isHeadLeftRightMove) * model->getMaxClipDuration();
            animData.headUpDownReplayTimestamp = std::fabs(instSettings.isHeadUpDownMove) * model->getMaxClipDuration();
          }

          mPerInstanceAnimData.at(animatedInstancesLookupToStore + i) = animData;

          auto& appearance = mInstanceAppearance.at(instanceToStore + i);
          if (playing) appearance.tint = glm::vec4(instances.at(i)->scriptMaterialColor, 1.0f);
          if (mRenderData.rdApplicationMode == appMode::edit) {
            if (currentSelectedInstance == instances.at(i)) {
              appearance.selection.x = mRenderData.rdSelectedInstanceHighlightValue;
            } else {
              appearance.selection.x = 1.0f;
            }

            if (mMousePick) {
              appearance.selection.y = static_cast<float>(instSettings.isInstanceIndexPosition);
            }
          } else {
            appearance.selection.x = 1.0f;
          }

          if (camSettings.csCamType == cameraType::firstPerson && instances.at(i) == cameraTarget) {
            firstPersonCamWorldPos = instanceToStore + i;
            firstPersonCamBoneMatrixPos = animatedInstancesToStore + i * numberOfBones;
          }

          if (!playing) instances.at(i)->updateAnimation(gameplayDelta);

          /* Spatial index for interaction and the minimap, not for physics. */
          const AABB bounds = model->getVisualBounds(instances.at(i)->getWorldTransformMatrix());
          instances.at(i)->setBoundingBox(BoundingBox3D(bounds.getMinPos(), bounds.getMaxPos() - bounds.getMinPos()));

          /* add instance to octree */
          mOctree->add(instSettings.isInstanceIndexPosition);

          mFaceAnimTimer.start();

          glm::vec4 morphData = glm::vec4(0.0f);
          if (instSettings.isFaceAnimType != faceAnimation::none)  {
            morphData.x = instSettings.isFaceAnimWeight;
            morphData.y = static_cast<int>(instSettings.isFaceAnimType) - 1;
            morphData.z = model->getAnimMeshVertexSize();
          }
          // Morph vertex shaders index this buffer by the same world slot as appearance.
          mFaceAnimPerInstanceData.at(instanceToStore + i) = morphData;

          mRenderData.rdFaceAnimTime += mFaceAnimTimer.stop();

          mWorldPosMatrices.at(instanceToStore + i) = instances.at(i)->getWorldTransformMatrix();

          /* path update */
          if (!gameplayPaused && (!mActivePlayLevels || mActivePlayLevels->entry) &&
              mRenderData.rdEnableNavigation && instSettings.isNavigationEnabled && !instances.at(i)->scriptParented &&
              !instances.at(i)->scriptKinematicPose && !instances.at(i)->scriptNavigationOwned && !instances.at(i)->scriptPhysicsRotation) {
            mPathFindingTimer.start();
            int pathTargetInstance = instSettings.isPathTargetInstance;

            /* invalid target, reset */
            if (pathTargetInstance >= mModelInstCamData.micAssimpInstances.size()) {
              pathTargetInstance = -1;
              instances.at(i)->setPathTargetInstanceId(pathTargetInstance);
            }

            int pathTargetInstanceTriIndex = -1;
            glm::vec3 pathTargetWorldPos = glm::vec3(0.0f);
            if (pathTargetInstance != -1) {
              /* target instance is always valid here */
              std::shared_ptr<AssimpInstance> targetInstance = mModelInstCamData.micAssimpInstances.at(pathTargetInstance);
              pathTargetInstanceTriIndex = targetInstance->getCurrentGroundTriangleIndex();
              pathTargetWorldPos = targetInstance->getWorldPosition();
            }

            /* do a path update only if both start and end triangle indices are valid and we or target changed its triangle */
            if ((instSettings.isCurrentGroundTriangleIndex > -1 && pathTargetInstanceTriIndex > -1) &&
              (instSettings.isCurrentGroundTriangleIndex != instSettings.isPathStartTriangleIndex ||
              pathTargetInstanceTriIndex != instSettings.isPathTargetTriangleIndex)) {
              instances.at(i)->setPathStartTriIndex(instSettings.isCurrentGroundTriangleIndex);
            instances.at(i)->setPathTargetTriIndex(pathTargetInstanceTriIndex);

            std::vector<int> pathToTarget = mPathFinder.findPath(instSettings.isCurrentGroundTriangleIndex, pathTargetInstanceTriIndex);

            /* disable navigation if target is unreachable */
            if (pathToTarget.empty()) {
              instances.at(i)->setNavigationEnabled(false);
              instances.at(i)->setPathTargetInstanceId(-1);
            } else {
              instances.at(i)->setPathToTarget(pathToTarget);
            }
              }

              std::vector<int> pathToTarget = instances.at(i)->getPathToTarget();

              /* remove first and last elements, they are the target centers of start and target triangles */
              if (pathToTarget.size() > 1) {
                pathToTarget.pop_back();
              }
              if (!pathToTarget.empty()) {
                pathToTarget.erase(pathToTarget.begin());
              }

              /* navigate to target */
              if (!pathToTarget.empty()) {
                /* navigate to next triangle, not the one we may stand on (start triangle)*/
                int nextTarget = pathToTarget.at(0);
                glm::vec3 destPos = mPathFinder.getTriangleCenter(nextTarget);
                instances.at(i)->rotateTo(destPos, gameplayDelta);
              } else {
                /* empty path means we have only the target itself left */
                instances.at(i)->rotateTo(pathTargetWorldPos, gameplayDelta);
              }

              if (mRenderData.rdDrawInstancePaths && pathTargetInstance > -1) {
                glm::vec3 pathColor = glm::vec3(0.4f, 1.0f, 0.4f);
                glm::vec3 pathYOffset = glm::vec3(0.0f, 1.0f, 0.0f);

                VkLineVertex vert;
                vert.color = pathColor;

                vert.position = instSettings.isWorldPosition + pathYOffset;
                mInstancePathMesh->vertices.emplace_back(vert);

                if (!pathToTarget.empty()) {
                  vert.position = mPathFinder.getTriangleCenter(pathToTarget.at(0)) + pathYOffset;
                  mInstancePathMesh->vertices.emplace_back(vert);

                  std::shared_ptr<VkLineMesh> pathMesh =
                  mPathFinder.getAsLineMesh(pathToTarget, pathColor, pathYOffset);

                  mInstancePathMesh->vertices.insert(mInstancePathMesh->vertices.end(), pathMesh->vertices.begin(), pathMesh->vertices.end());

                  vert.position = mPathFinder.getTriangleCenter(pathToTarget.at(pathToTarget.size() - 1)) + pathYOffset;
                  mInstancePathMesh->vertices.emplace_back(vert);
                }

                vert.position = pathTargetWorldPos + pathYOffset;
                mInstancePathMesh->vertices.emplace_back(vert);
              }
              mRenderData.rdPathFindingTime += mPathFindingTimer.stop();
          }

          /* neighbor triangles */
          mLevelGroundNeighborUpdateTimer.start();
          int groundTri = instSettings.isCurrentGroundTriangleIndex;
          if (groundTri > -1) {
            std::vector<int> neighborIndices = mPathFinder.getGroundTriangleNeighbors(groundTri);
            instances.at(i)->setNeighborGroundTriangleIndices(neighborIndices);

            std::shared_ptr<VkLineMesh> neighborMesh =
            mPathFinder.getAsTriangleMesh(neighborIndices, glm::vec3(1.0f, 0.0f, 1.0f), glm::vec3(0.0f, 0.0f, 0.8f), glm::vec3(0.0f, 0.01f, 0.0f));
            mLevelGroundNeighborsMesh->vertices.insert(mLevelGroundNeighborsMesh->vertices.end(),
              neighborMesh->vertices.begin(), neighborMesh->vertices.end());
          }
          mRenderData.rdLevelGroundNeighborUpdateTime += mLevelGroundNeighborUpdateTimer.stop();
        }

        size_t trsMatrixSize = numberOfBones * numberOfInstances * sizeof(glm::mat4);

        mRenderData.rdMatrixGenerateTime += mMatrixGenerateTimer.stop();
        mRenderData.rdMatricesSize += trsMatrixSize;

        instanceToStore += numberOfInstances;
        animatedInstancesToStore += numberOfInstances * numberOfBones;
        animatedInstancesLookupToStore += numberOfInstances;
      } else {
        /* non-animated models */
        mMatrixGenerateTimer.start();

        for (unsigned int i = 0; i < numberOfInstances; ++i) {
          InstanceSettings instSettings = instances.at(i)->getInstanceSettings();

          auto& appearance = mInstanceAppearance.at(instanceToStore + i);
          if (playing) appearance.tint = glm::vec4(instances.at(i)->scriptMaterialColor, 1.0f);
          if (mRenderData.rdApplicationMode == appMode::edit) {
            if (currentSelectedInstance == instances.at(i)) {
              appearance.selection.x = mRenderData.rdSelectedInstanceHighlightValue;
            } else {
              appearance.selection.x = 1.0f;
            }

            if (mMousePick) {
              appearance.selection.y = static_cast<float>(instSettings.isInstanceIndexPosition);
            }
          } else {
            appearance.selection.x = 1.0f;
          }

          /* Spatial index for interaction and the minimap, not for physics. */
          const AABB bounds = model->getVisualBounds(instances.at(i)->getWorldTransformMatrix());
          instances.at(i)->setBoundingBox(BoundingBox3D(bounds.getMinPos(), bounds.getMaxPos() - bounds.getMinPos()));

          /* add instance to octree */
          mOctree->add(instSettings.isInstanceIndexPosition);

          mWorldPosMatrices.at(instanceToStore + i) = instances.at(i)->getWorldTransformMatrix();

        }

        mRenderData.rdMatrixGenerateTime += mMatrixGenerateTimer.stop();
        mRenderData.rdMatricesSize += numberOfInstances * sizeof(glm::mat4);

        instanceToStore += numberOfInstances;
      }

    }
  }

  /* upload vertex data for instance paths and neighbor triangles */
  mUploadToVBOTimer.start();
  VertexBuffer::uploadData(mRenderData, mInstancePathVertexBuffer, *mInstancePathMesh);
  VertexBuffer::uploadData(mRenderData, mGroundMeshNeighborVertexBuffer, *mLevelGroundNeighborsMesh);
  mRenderData.rdUploadToVBOTime += mUploadToVBOTimer.stop();

  /* we need to update descriptors after the upload if buffer size changed */
  bool bufferResized = false;
  mUploadToUBOTimer.start();
  bufferResized = ShaderStorageBuffer::uploadSsboData(mRenderData, mPerInstanceAnimDataBuffer, mPerInstanceAnimData);
  bufferResized |= ShaderStorageBuffer::uploadSsboData(mRenderData, mInstanceAppearanceBuffer, mInstanceAppearance);
  bufferResized |= ShaderStorageBuffer::uploadSsboData(mRenderData, mFaceAnimPerInstanceDataBuffer, mFaceAnimPerInstanceData);
  mRenderData.rdUploadToUBOTime += mUploadToUBOTimer.stop();

  /* resize SSBO if needed */
  bufferResized |= ShaderStorageBuffer::checkForResize(mRenderData, mShaderTRSMatrixBuffer, boneMatrixBufferSize * 3 * sizeof(glm::vec4));
  bufferResized |= ShaderStorageBuffer::checkForResize(mRenderData, mShaderBoneMatrixBuffer, boneMatrixBufferSize * sizeof(glm::mat4));

  if (bufferResized) {
    updateDescriptorSets();
    updateComputeDescriptorSets();
  }

  /* record compute commands */
  result = vkResetFences(mRenderData.rdVkbDevice.device, 1, &mRenderData.rdComputeFence);
  if (result != VK_SUCCESS) {
    Logger::log(1, "%s error: compute fence reset failed (error: %i)\n", __FUNCTION__, result);
    return false;
  }

  if (animatedModelLoaded) {
    uint32_t computeShaderModelOffset = 0;
    uint32_t computeShaderInstanceOffset = 0;
    if (!CommandBuffer::reset(mRenderData.rdComputeCommandBuffer, 0)) {
      Logger::log(1, "%s error: failed to reset compute command buffer\n", __FUNCTION__);
      return false;
    }

    if (!CommandBuffer::beginSingleShot(mRenderData.rdComputeCommandBuffer)) {
      Logger::log(1, "%s error: failed to begin compute command buffer\n", __FUNCTION__);
      return false;
    }

    for (const auto& model : mModelInstCamData.micModelList) {
      size_t numberOfInstances = mModelInstCamData.micAssimpInstancesPerModel[model->getModelFileName()].size();
      if (numberOfInstances > 0 && model->getTriangleCount() > 0) {

        /* compute shader for animated models only */
        if (model->hasAnimations() && !model->getBoneList().empty()) {
          size_t numberOfBones = model->getBoneList().size();

          runComputeShaders(model, numberOfInstances, computeShaderModelOffset, computeShaderInstanceOffset);

          computeShaderModelOffset += numberOfInstances * numberOfBones;
          computeShaderInstanceOffset += numberOfInstances;
        }
      }
    }

    if (!CommandBuffer::end(mRenderData.rdComputeCommandBuffer)) {
      Logger::log(1, "%s error: failed to end compute command buffer\n", __FUNCTION__);
      return false;
    }

    /* submit compute commands */
    VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;

    VkSubmitInfo computeSubmitInfo{};
    computeSubmitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    computeSubmitInfo.commandBufferCount = 1;
    computeSubmitInfo.pCommandBuffers = &mRenderData.rdComputeCommandBuffer;
    computeSubmitInfo.waitSemaphoreCount = 1;
    computeSubmitInfo.pWaitSemaphores = &mRenderData.rdGraphicSemaphore;
    computeSubmitInfo.pWaitDstStageMask = &waitStage;

    result = vkQueueSubmit(mRenderData.rdComputeQueue, 1, &computeSubmitInfo, mRenderData.rdComputeFence);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: failed to submit compute command buffer (%i)\n", __FUNCTION__, result);
      return false;
    };
  } else {
    /* do an empty submit if we don't have animated models to satisfy fence and semaphore */
    VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;

    VkSubmitInfo computeSubmitInfo{};
    computeSubmitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    computeSubmitInfo.waitSemaphoreCount = 1;
    computeSubmitInfo.pWaitSemaphores = &mRenderData.rdGraphicSemaphore;
    computeSubmitInfo.pWaitDstStageMask = &waitStage;

    result = vkQueueSubmit(mRenderData.rdComputeQueue, 1, &computeSubmitInfo, mRenderData.rdComputeFence);
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: failed to submit compute command buffer (%i)\n", __FUNCTION__, result);
      return false;
    };
  }

  /* we must wait for the compute shaders to finish before we can read the bone data */
  result = vkWaitForFences(mRenderData.rdVkbDevice.device, 1, &mRenderData.rdComputeFence, VK_TRUE, UINT64_MAX);
  if (result != VK_SUCCESS) {
    Logger::log(1, "%s error: waiting for compute fence failed (error: %i)\n", __FUNCTION__, result);
    return false;
  }

  /* First-person cameras can also be transferred to a model without bones. */
  if (camSettings.csCamType == cameraType::firstPerson && cameraTarget) {
    const auto model = cameraTarget->getModel();
    const auto offsetMatrix = glm::translate(glm::mat4(1.0f), camSettings.csFirstPersonOffsets);
    const auto numberOfBones = model->getBoneList().size();
    if (firstPersonCamBoneMatrixPos >= 0 && firstPersonCamWorldPos >= 0 && numberOfBones > 0) {
      const int selectedBone = std::clamp(camSettings.csFirstPersonBoneToFollow, 0, static_cast<int>(numberOfBones) - 1);
      mDownloadFromUBOTimer.start();
      const auto boneMatrix = ShaderStorageBuffer::getSsboDataMat4(mRenderData, mShaderBoneMatrixBuffer,
          firstPersonCamBoneMatrixPos + selectedBone);
      mRenderData.rdDownloadFromUBOTime += mDownloadFromUBOTimer.stop();
      cam->setBoneMatrix(mWorldPosMatrices.at(firstPersonCamWorldPos) * boneMatrix * offsetMatrix *
          model->getInverseBoneOffsetMatrix(selectedBone));
    } else {
      cam->setBoneMatrix(cameraTarget->getWorldTransformMatrix() * offsetMatrix);
    }
  }

  /* inverse kinematics */
  if (mRenderData.rdDrawIKDebugLines) {
    mIKFootPointMesh->vertices.clear();
  }

  if (mRenderData.rdEnableFeetIK && boneMatrixBufferSize > 0) {
    mIKTimer.start();

    mIKMatrices.clear();
    mIKMatrices.resize(boneMatrixBufferSize);
    mTRSData.clear();
    mTRSData.resize(boneMatrixBufferSize);

    /* read back all node positions for foot positions  */
    mDownloadFromUBOTimer.start();
    mIKMatrices = ShaderStorageBuffer::getSsboDataMat4(mRenderData, mShaderBoneMatrixBuffer, 0, boneMatrixBufferSize);
    mTRSData = ShaderStorageBuffer::getSsboDataTRSMatrixData(mRenderData, mShaderTRSMatrixBuffer, 0, boneMatrixBufferSize);
    mRenderData.rdDownloadFromUBOTime += mDownloadFromUBOTimer.stop();

    /* resize SSBO if needed */
    bool bufferResized = false;
    bufferResized = ShaderStorageBuffer::checkForResize(mRenderData, mIKBoneMatrixBuffer, boneMatrixBufferSize * sizeof(glm::mat4));
    bufferResized |= ShaderStorageBuffer::checkForResize(mRenderData, mIKTRSMatrixBuffer, boneMatrixBufferSize * 3 * sizeof(glm::vec4));

    if (bufferResized) {
      updateIKComputeDescriptorSets();
    }

    uint32_t ikModelOffset = 0;
    uint32_t ikAnimatedModelOffset = 0;
    for (const auto& model : mModelInstCamData.micModelList) {
      size_t numberOfInstances = mModelInstCamData.micAssimpInstancesPerModel[model->getModelFileName()].size();
      std::vector<std::shared_ptr<AssimpInstance>> instances = mModelInstCamData.micAssimpInstancesPerModel[model->getModelFileName()];

      if (numberOfInstances > 0 && model->getTriangleCount() > 0) {

        /* animated models only */
        if (model->hasAnimations() && !model->getBoneList().empty()) {

          size_t numberOfBones = model->getBoneList().size();
          ModelSettings modSettings = model->getModelSettings();

          for (int foot = 0; foot < modSettings.msFootIKChainPair.size(); ++foot) {
            mNewNodePositions.at(foot).clear();
          }

          /* get positions of left and right foot from final world positions */
          for (size_t i = 0; i < numberOfInstances; ++i) {
            InstanceSettings instSettings = instances.at(i)->getInstanceSettings();
            for (int foot = 0; foot < modSettings.msFootIKChainPair.size(); ++foot) {

              int nodeChainSize = modSettings.msFootIKChainNodes[foot].size();

              /* no data (yet), continue */
              if (nodeChainSize == 0) {
                continue;
              }

              /* extract foot position from world position matrix */
              int footNodeId = modSettings.msFootIKChainPair.at(foot).first;

              glm::vec3 footWorldPos = Tools::extractGlobalPosition(mWorldPosMatrices.at(ikModelOffset + i) *
                mIKMatrices.at(ikAnimatedModelOffset + i * numberOfBones + footNodeId) *
                model->getInverseBoneOffsetMatrix(footNodeId));
              float footDistAboveGround = std::fabs(instSettings.isWorldPosition.y - footWorldPos.y);

              const AABB instanceAABB = model->getVisualBounds(instances.at(i)->getWorldTransformMatrix());
              float instanceHeight = instanceAABB.getMaxPos().y - instanceAABB.getMinPos().y;
              float instanceHalfHeight = instanceHeight / 2.0f;

              VkLineVertex vert;
              glm::vec3 hitPoint = footWorldPos;
              const auto ground = mPhysX.raycastLevel(footWorldPos + glm::vec3(0, instanceHalfHeight, 0), instanceHeight);
              if (ground) {
                hitPoint = ground->position + glm::vec3(0, footDistAboveGround, 0);
                if (mRenderData.rdDrawIKDebugLines) {
                  const auto surface = glm::rotation(glm::vec3(0, 1, 0), ground->normal);
                  vert.color = glm::vec3(1.0f);
                  for (const auto& offset : {glm::vec3(-0.5f, 0, 0), glm::vec3(0.5f, 0, 0),
                                             glm::vec3(0, 0, -0.5f), glm::vec3(0, 0, 0.5f)}) {
                    vert.position = ground->position + surface * offset + glm::vec3(0, 0.01f, 0);
                    mIKFootPointMesh->vertices.push_back(vert);
                  }
                }
              }

              /* extract world positions of IK chain nodes */
              mIKWorldPositionsToSolve.clear();

              for (int nodeId : modSettings.msFootIKChainNodes[foot]) {
                mIKWorldPositionsToSolve.emplace_back(mWorldPosMatrices.at(ikModelOffset + i) *
                  mIKMatrices.at(ikAnimatedModelOffset + i * numberOfBones + nodeId) *
                  model->getInverseBoneOffsetMatrix(nodeId));
              }

              mIKSolvedPositions = mIKSolver.solveFARBIK(mIKWorldPositionsToSolve, hitPoint);
              mNewNodePositions.at(foot).insert(mNewNodePositions.at(foot).end(),
                mIKSolvedPositions.begin(), mIKSolvedPositions.end());

              /* draw a cross for every node in the node chain to mark the final position */
              if (mRenderData.rdDrawIKDebugLines) {
                for (const auto& position : mIKSolvedPositions) {
                  vert.color = glm::vec3(0.1f, 0.6f, 0.8f);

                  vert.position = position - glm::vec3(-0.5f, 0.0f, 0.0f);
                  mIKFootPointMesh->vertices.push_back(vert);
                  vert.position = position - glm::vec3(0.5f, 0.0f, 0.0f);
                  mIKFootPointMesh->vertices.push_back(vert);
                  vert.position = position - glm::vec3(0.0f, 0.0f, 0.5f);
                  mIKFootPointMesh->vertices.push_back(vert);
                  vert.position = position - glm::vec3(0.0f, 0.0f, -0.5f);
                  mIKFootPointMesh->vertices.push_back(vert);
                }
              }
            }
          }

          /* we need to ROTATE the original bones to get the final position, starting with the root node */
          for (int foot = 0; foot < modSettings.msFootIKChainPair.size(); ++foot) {
            int nodeChainSize = modSettings.msFootIKChainNodes[foot].size();

            /* no data (yet), continue */
            if (nodeChainSize == 0) {
              continue;
            }

            /* we need to run the compute shader for every node of the IK chain */
            for (int index = nodeChainSize - 1; index > 0; --index) {

              /* apply the local rotation to the bones to have the same rotations as the IK result */
              for (size_t i = 0; i < numberOfInstances; ++i) {
                int nodeId = modSettings.msFootIKChainNodes[foot].at(index);
                int nextNodeId = modSettings.msFootIKChainNodes[foot].at(index - 1);

                glm::vec3 position = Tools::extractGlobalPosition(mWorldPosMatrices.at(ikModelOffset + i) *
                  mIKMatrices.at(ikAnimatedModelOffset + i * numberOfBones + nodeId) *
                  model->getInverseBoneOffsetMatrix(nodeId));
                glm::vec3 nextPosition = Tools::extractGlobalPosition(mWorldPosMatrices.at(ikModelOffset + i) *
                  mIKMatrices.at(ikAnimatedModelOffset + i * numberOfBones + nextNodeId) *
                  model->getInverseBoneOffsetMatrix(nextNodeId));

                glm::vec3 toNext = glm::normalize(nextPosition - position);
                int newNodePosOffset = i * nodeChainSize + index;
                glm::vec3 toDesired =
                  glm::normalize(mNewNodePositions.at(foot).at(newNodePosOffset - 1) - mNewNodePositions.at(foot).at(newNodePosOffset));
                glm::quat nodeRotation = glm::rotation(toNext, toDesired);

                glm::quat rotation = Tools::extractGlobalRotation(mWorldPosMatrices.at(ikModelOffset + i) *
                  mIKMatrices.at(ikAnimatedModelOffset + i * numberOfBones + nodeId) *
                  model->getInverseBoneOffsetMatrix(nodeId));
                glm::quat localRotation = rotation * nodeRotation * glm::conjugate(rotation);

                glm::quat currentRotation = mTRSData.at(ikAnimatedModelOffset + i * numberOfBones + nodeId).rotation;
                glm::quat newRotation = currentRotation * localRotation;

                mTRSData.at(ikAnimatedModelOffset + i * numberOfBones + nodeId).rotation = newRotation;
              }
              /* un the compute shader to create the bone matrices  */
              runIKComputeShaders(model, numberOfInstances, ikAnimatedModelOffset);
            }
          }

         ikAnimatedModelOffset += numberOfBones * numberOfInstances;
         ikModelOffset += numberOfInstances;
        } else {
          /* just skip the world pos offset for any non-animated models inbetween */
         ikModelOffset += numberOfInstances;
        }
      }
    }

    if (!mIKFootPointMesh->vertices.empty()) {
      mUploadToVBOTimer.start();
      VertexBuffer::uploadData(mRenderData, mIKLinesVertexBuffer, *mIKFootPointMesh);
      mRenderData.rdUploadToVBOTime += mUploadToVBOTimer.stop();
    }

    /* update original bone matrix buffer for drawing */
    mUploadToUBOTimer.start();
    ShaderStorageBuffer::uploadSsboData(mRenderData, mShaderBoneMatrixBuffer, mIKMatrices);
    mRenderData.rdUploadToUBOTime += mUploadToUBOTimer.stop();

    mRenderData.rdIKTime += mIKTimer.stop();
  }

  /* find interactions */
  mInteractionTimer.start();
  findInteractionInstances();
  mRenderData.rdInteractionTime += mInteractionTimer.stop();

  if (mRenderData.rdApplicationMode == appMode::edit) {
    handleMovementKeys(deltaTime);
  }

  /* save mouse wheel (FOV/ortho scale) after 250ms of inactiviy */
  if (!playing && mMouseWheelScrolling) {
    std::chrono::time_point<std::chrono::steady_clock> now = std::chrono::steady_clock::now();
    float scrollDelta = std::chrono::duration_cast<std::chrono::microseconds>(now - mMouseWheelLastScrollTime).count() / 1'000'000.0f;
    if (scrollDelta > 0.25f) {
      mModelInstCamData.micSettingsContainer->applyEditCameraSettings(cam, camSettings, mSavedCameraWheelSettings);

      setConfigDirtyFlag(true);

      mMouseWheelScrolling = false;
    }
  }

  mMatrixGenerateTimer.start();
  cam->updateCamera(mRenderData, gameplayDelta);
  if (auto* audio = mModelInstCamData.micAudioManager) {
    audio->updateScene(mModelInstCamData.micAssimpInstances, *cam, mPhysX, deltaTime,
                       mRenderData.rdApplicationMode == appMode::play);
  }

  const auto renderView = playing ? mPlayCameras.ComposeView(mScriptRuntime.IsPaused() ? 0.0f : gameplayDelta) :
      PlayCameras::RenderView{cam->getViewMatrix(), static_cast<float>(camSettings.csFieldOfView), camSettings.csOrthoScale};
  const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;

  // Auf ganze Framebuffer-Pixel begrenzen.
  // Voraussetzung: rdWidth/rdHeight enthalten die Framebuffer-GrÃƒÂ¯Ã‚Â¿Ã‚Â½ÃƒÂ¯Ã‚Â¿Ã‚Â½e.
  const int framebufferWidth = static_cast<int>(mRenderData.rdVkbSwapchain.extent.width);
  const int framebufferHeight = static_cast<int>(mRenderData.rdVkbSwapchain.extent.height);

  const int x0 = playing ? 0 : std::clamp(
      static_cast<int>(mRenderData.rdSceneViewportPos.x * scale.x),
      0, framebufferWidth
  );

  const int y0 = playing ? 0 : std::clamp(
      static_cast<int>(mRenderData.rdSceneViewportPos.y * scale.y),
      0, framebufferHeight
  );

  const int x1 = playing ? framebufferWidth : std::clamp(
      static_cast<int>(
          (mRenderData.rdSceneViewportPos.x +
              mRenderData.rdSceneViewportSize.x) * scale.x
          ),
      x0, framebufferWidth
  );

  const int y1 = playing ? framebufferHeight : std::clamp(
      static_cast<int>(
          (mRenderData.rdSceneViewportPos.y +
              mRenderData.rdSceneViewportSize.y) * scale.y
          ),
      y0, framebufferHeight
  );

  const int sceneWidth = x1 - x0;
  const int sceneHeight = y1 - y0;

  if (sceneWidth > 0 && sceneHeight > 0) {
      const float aspect =
          static_cast<float>(sceneWidth) /
          static_cast<float>(sceneHeight);

      if (camSettings.csCamProjection == cameraProjection::perspective) {
          mMatrices.projectionMatrix = glm::perspectiveRH_ZO(
              glm::radians(renderView.fov),
              aspect,
              0.1f,
              500.0f
          );
      }
      else {
          const float orthoScaling = renderView.orthoScale;
          const float horizontal = aspect * orthoScaling;
          const float vertical = orthoScaling;
          const float nearFar = 75.0f * orthoScaling;

          mMatrices.projectionMatrix = glm::orthoRH_ZO(
              -horizontal, horizontal,
              -vertical, vertical,
              -nearFar, nearFar
          );
      }
      mMatrices.projectionMatrix[1][1] *= -1.0f;
  }

  mMatrices.viewMatrix = renderView.view;
  if (playing) mPlayCameras.Present(mMatrices.projectionMatrix * mMatrices.viewMatrix,
      glm::vec2(x0, y0), glm::vec2(sceneWidth, sceneHeight));

  if (mRenderData.rdEnableTimeOfDay) {
      /* search the two values we are inbetween */
      timeOfDay lowestToD = timeOfDay::midnight;
      for (const auto& tofd : mRenderData.rdTimeOfDayLightSettings) {
          if (tofd.second.timeStamp <= mRenderData.rdTimeOfDay) {
              lowestToD = tofd.first;
          }
      }

      timeOfDay nextToD = lowestToD + 1;
      if (nextToD == timeOfDay::NUM) {
          nextToD = timeOfDay::midnight;
      }

      TimeOfDayLightParameters first = mRenderData.rdTimeOfDayLightSettings[lowestToD];
      TimeOfDayLightParameters second = mRenderData.rdTimeOfDayLightSettings[nextToD];

      /* scale the mix factor equally on the range between the two timestamps */
      float mixFactor = (mRenderData.rdTimeOfDay - first.timeStamp) / (second.timeStamp - first.timeStamp);

      /* calculate mixed values */
      mRenderData.rdLightSourceAngleEastWest = glm::mix(first.lightAngleEW, second.lightAngleEW, mixFactor);
      mRenderData.rdLightSourceAngleNorthSouth = glm::mix(first.lightAngleNS, second.lightAngleNS, mixFactor);
      mRenderData.rdLightSourceIntensity = glm::mix(first.lightIntensity, second.lightIntensity, mixFactor);
      mRenderData.rdLightSourceColor = glm::mix(first.lightColor, second.lightColor, mixFactor);
  }

  /* light source angle - X axis is east-west */
  glm::vec4 lightPos;
  lightPos.x = std::cos(glm::radians(mRenderData.rdLightSourceAngleEastWest));
  lightPos.y = std::sin(glm::radians(mRenderData.rdLightSourceAngleEastWest)) * std::sin(glm::radians(mRenderData.rdLightSourceAngleNorthSouth));
  lightPos.z = std::cos(glm::radians(mRenderData.rdLightSourceAngleNorthSouth));
  lightPos.w = 0.0f; // alpha, ignored

  const scripting::ScriptEnvironmentOverrides noOverrides;
  const auto& environment = playing ? mScriptRuntime.EnvironmentOverrides() : noOverrides;
  mMatrices.lighting = composeSceneLighting(lightPos, mRenderData.rdLightSourceColor,
      mRenderData.rdLightSourceIntensity, mRenderData.rdFogDensity, environment);

  const auto& lights = environment.pointLights ? *environment.pointLights : mRenderData.rdPointLights;
  const auto lightCount = std::min(lights.size(), MaxPointLights);
  mMatrices.pointLightInfo.x = static_cast<uint32_t>(lightCount);
  for (std::size_t i = 0; i < lightCount; ++i) {
    const auto& light = lights[i];
    mMatrices.pointLights[i] = { glm::vec4(light.position, light.range), glm::vec4(light.color, light.intensity) };
  }

  mRenderData.rdMatrixGenerateTime += mMatrixGenerateTimer.stop();

  /* we need to update descriptors after the upload if buffer size changed */
  mUploadToUBOTimer.start();
  UniformBuffer::uploadData(mRenderData, mPerspectiveViewMatrixUBO, mMatrices);
  bufferResized = ShaderStorageBuffer::uploadSsboData(mRenderData, mShaderModelRootMatrixBuffer, mWorldPosMatrices);
  mRenderData.rdUploadToUBOTime += mUploadToUBOTimer.stop();

  if (bufferResized) {
      updateDescriptorSets();
  }

  /* clear and resize world pos matrix for level data */
  mLevelWorldPosMatrices.clear();
  mLevelWorldPosMatrices.resize(mModelInstCamData.micLevels.size());

  int levelToStore = 0;
  for (const auto& level : mModelInstCamData.micLevels) {
      if (level->getTriangleCount() == 0) {
          continue;
      }
      mLevelWorldPosMatrices.at(levelToStore) = level->getWorldTransformMatrix();
      ++levelToStore;
  }

  /* we need to update descriptors after the upload if buffer size changed */
  mUploadToUBOTimer.start();
  bufferResized = ShaderStorageBuffer::uploadSsboData(mRenderData, mShaderLevelRootMatrixBuffer, mLevelWorldPosMatrices);
  mRenderData.rdUploadToUBOTime += mUploadToUBOTimer.stop();

  if (bufferResized) {
      updateLevelDescriptorSets();
  }

  /* start with graphics rendering */
  result = vkResetFences(mRenderData.rdVkbDevice.device, 1, &mRenderData.rdRenderFence);
  if (result != VK_SUCCESS) {
      Logger::log(1, "%s error:  fence reset failed (error: %i)\n", __FUNCTION__, result);
      return false;
  }

  if (!CommandBuffer::reset(mRenderData.rdCommandBuffer, 0)) {
      Logger::log(1, "%s error: failed to reset command buffer\n", __FUNCTION__);
      return false;
  }

  if (!CommandBuffer::beginSingleShot(mRenderData.rdCommandBuffer)) {
      Logger::log(1, "%s error: failed to begin command buffer\n", __FUNCTION__);
      return false;
  }

  std::vector<VkClearValue> colorClearValues{};
  VkClearValue colorClearValue;
  colorClearValue.color = { { 0.25f, 0.25f, 0.25f, 1.0f } };
  colorClearValues.emplace_back(colorClearValue);

  VkClearValue depthValue;
  depthValue.depthStencil.depth = 1.0f;

  std::vector<VkClearValue> clearValues{};
  clearValues.insert(clearValues.end(), colorClearValues.begin(), colorClearValues.end());
  clearValues.emplace_back(depthValue);
  VkClearValue normalClear{};
  normalClear.color = {{0.5f, 0.5f, 0.0f, 1.0f}};
  clearValues.emplace_back(normalClear);

  VkRenderPassBeginInfo rpInfo{};
  rpInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
  rpInfo.renderPass = mRenderData.rdLevelRenderpass;
  rpInfo.framebuffer = mRenderData.rdSceneFramebuffers.at(imageIndex);

  rpInfo.renderArea.offset.x = 0;
  rpInfo.renderArea.offset.y = 0;
  rpInfo.renderArea.extent = mRenderData.rdVkbSwapchain.extent;

  rpInfo.clearValueCount = static_cast<uint32_t>(clearValues.size());
  rpInfo.pClearValues = clearValues.data();

  VkViewport sceneViewport{};
  sceneViewport.x = static_cast<float>(x0);
  sceneViewport.y = static_cast<float>(y0);
  sceneViewport.width = static_cast<float>(std::max(sceneWidth, 1));
  sceneViewport.height = static_cast<float>(std::max(sceneHeight, 1));
  sceneViewport.minDepth = 0.0f;
  sceneViewport.maxDepth = 1.0f;

  VkRect2D sceneScissor{};
  sceneScissor.offset = { x0, y0 };
  sceneScissor.extent = {
      static_cast<uint32_t>(sceneWidth),
      static_cast<uint32_t>(sceneHeight)
  };

  vkCmdSetViewport(mRenderData.rdCommandBuffer, 0, 1, &sceneViewport);
  vkCmdSetScissor(mRenderData.rdCommandBuffer, 0, 1, &sceneScissor);
  /* draw skybox and levels first */
  vkCmdBeginRenderPass(mRenderData.rdCommandBuffer, &rpInfo, VK_SUBPASS_CONTENTS_INLINE);

  /* draw skybox only in perspective projection */
  if (environment.skyboxVisible.value_or(mRenderData.rdDrawSkybox) && mSkyboxTexture.descriptorSet && camSettings.csCamProjection == cameraProjection::perspective) {
    vkCmdBindPipeline(mRenderData.rdCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
      mRenderData.rdSkyboxPipeline);

    vkCmdBindDescriptorSets(mRenderData.rdCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
     mRenderData.rdSkyboxPipelineLayout, 0, 1,
     &mSkyboxTexture.descriptorSet, 0, nullptr);
    vkCmdBindDescriptorSets(mRenderData.rdCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
      mRenderData.rdSkyboxPipelineLayout, 1, 1,
      &mRenderData.rdSkyboxDescriptorSet, 0, nullptr);

    VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(mRenderData.rdCommandBuffer, 0, 1, &mSkyboxBuffer.buffer, &offset);

    vkCmdDraw(mRenderData.rdCommandBuffer, mSkyboxVertexCount, 1, 0, 0);
  }

  uint32_t levelPosOffset = 0;
  for (const auto& level : mModelInstCamData.micLevels) {
    if (level->getTriangleCount() == 0) {
      continue;
    }

    vkCmdBindPipeline(mRenderData.rdCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
      mRenderData.rdAssimpLevelPipeline);

    vkCmdBindDescriptorSets(mRenderData.rdCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
      mRenderData.rdAssimpLevelPipelineLayout, 1, 1,
      &mRenderData.rdAssimpLevelDescriptorSet, 0, nullptr);

    mUploadToUBOTimer.start();
    mModelData.pkWorldPosOffset = levelPosOffset;
    vkCmdPushConstants(mRenderData.rdCommandBuffer, mRenderData.rdAssimpLevelPipelineLayout,
      VK_SHADER_STAGE_VERTEX_BIT, 0, static_cast<uint32_t>(sizeof(VkPushConstants)), &mModelData);

    mRenderData.rdUploadToUBOTime += mUploadToUBOTimer.stop();
    level->draw(mRenderData);
    ++levelPosOffset;
  }

  vkCmdEndRenderPass(mRenderData.rdCommandBuffer);

  /* draw instances second */
  if (mMousePick) {
    rpInfo.renderPass = mRenderData.rdSelectionRenderpass;
    rpInfo.framebuffer = mRenderData.rdSelectionFramebuffers.at(imageIndex);

    VkClearValue selectionClearValue;
    selectionClearValue.color = { { -1.0f } };

    clearValues.clear();
    /* first value will be ignored, loadOp is VK_ATTACHMENT_LOAD_OP_LOAD */
    clearValues.emplace_back(colorClearValue);
    clearValues.emplace_back(selectionClearValue);

    rpInfo.clearValueCount = static_cast<uint32_t>(clearValues.size());
    rpInfo.pClearValues = clearValues.data();
  } else {
    rpInfo.renderPass = mRenderData.rdRenderpass;
    rpInfo.framebuffer = mRenderData.rdSceneFramebuffers.at(imageIndex);

    rpInfo.clearValueCount = 0;
    rpInfo.pClearValues = VK_NULL_HANDLE;
  }

  vkCmdBeginRenderPass(mRenderData.rdCommandBuffer, &rpInfo, VK_SUBPASS_CONTENTS_INLINE);

  uint32_t worldPosOffset = 0;
  uint32_t skinMatOffset = 0;
  const auto cameraVisibility = playing ? mPlayCameras.VisibilityMask() : scripting::AllGameplayLayers;
  std::vector<InstanceDrawRange> visibleRanges;
  for (const auto& model : mModelInstCamData.micModelList) {
    const auto& instances = mModelInstCamData.micAssimpInstancesPerModel[model->getModelFileName()];
    const auto numberOfInstances = static_cast<uint32_t>(instances.size());
    if (numberOfInstances > 0 && model->getTriangleCount() > 0) {
      const InstanceDrawRange fullRange{0, numberOfInstances};
      std::span<const InstanceDrawRange> ranges(&fullRange, 1);
      if (playing) {
        collectVisibleInstanceRanges(numberOfInstances,
            [&](uint32_t i) {
              const auto& instance = *instances[i];
              return playModelVisible(instance.scriptModelVisible, instance.getGameplayLayer(), cameraVisibility);
            }, visibleRanges);
        ranges = visibleRanges;
      }
      if (ranges.empty()) {
        // Upload and compute still use the full model group, including hidden slots.
        worldPosOffset += numberOfInstances;
        if (model->hasAnimations()) skinMatOffset += numberOfInstances * model->getBoneList().size();
        continue;
      }

      /* animated models */
      if (model->hasAnimations() && !model->getBoneList().empty()) {
        size_t numberOfBones = model->getBoneList().size();

        /* draw all meshes without morph anims first */
        if (mMousePick && mRenderData.rdApplicationMode == appMode::edit) {
          vkCmdBindPipeline(mRenderData.rdCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
            mRenderData.rdAssimpSkinningSelectionPipeline);

          vkCmdBindDescriptorSets(mRenderData.rdCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
            mRenderData.rdAssimpSkinningSelectionPipelineLayout, 1, 1,
           &mRenderData.rdAssimpSkinningSelectionDescriptorSet, 0, nullptr);
        } else {
          vkCmdBindPipeline(mRenderData.rdCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
            mRenderData.rdAssimpSkinningPipeline);

          vkCmdBindDescriptorSets(mRenderData.rdCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
            mRenderData.rdAssimpSkinningPipelineLayout, 1, 1,
            &mRenderData.rdAssimpSkinningDescriptorSet, 0, nullptr);
        }

        mUploadToUBOTimer.start();
        mModelData.pkModelStride = numberOfBones;
        mModelData.pkWorldPosOffset = worldPosOffset;
        mModelData.pkSkinMatOffset = skinMatOffset;
        if (mMousePick && mRenderData.rdApplicationMode == appMode::edit) {
          vkCmdPushConstants(mRenderData.rdCommandBuffer, mRenderData.rdAssimpSkinningSelectionPipelineLayout,
            VK_SHADER_STAGE_VERTEX_BIT, 0, static_cast<uint32_t>(sizeof(VkPushConstants)), &mModelData);
        } else {
          vkCmdPushConstants(mRenderData.rdCommandBuffer, mRenderData.rdAssimpSkinningPipelineLayout,
            VK_SHADER_STAGE_VERTEX_BIT, 0, static_cast<uint32_t>(sizeof(VkPushConstants)), &mModelData);
        }
        mRenderData.rdUploadToUBOTime += mUploadToUBOTimer.stop();

        model->drawInstancedNoMorphAnims(mRenderData, ranges, mMousePick);

        /* and if the model has morph anims, draw them in a separate pass  */
        if (model->hasAnimMeshes()) {
          if (mMousePick && mRenderData.rdApplicationMode == appMode::edit) {
            vkCmdBindPipeline(mRenderData.rdCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
              mRenderData.rdAssimpSkinningMorphSelectionPipeline);

            vkCmdBindDescriptorSets(mRenderData.rdCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
              mRenderData.rdAssimpSkinningMorphSelectionPipelineLayout, 1, 1,
              &mRenderData.rdAssimpSkinningMorphSelectionDescriptorSet, 0, nullptr);
          } else {
            vkCmdBindPipeline(mRenderData.rdCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
              mRenderData.rdAssimpSkinningMorphPipeline);

            vkCmdBindDescriptorSets(mRenderData.rdCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
              mRenderData.rdAssimpSkinningMorphPipelineLayout, 1, 1,
              &mRenderData.rdAssimpSkinningMorphDescriptorSet, 0, nullptr);
          }

          mUploadToUBOTimer.start();
          mModelData.pkModelStride = numberOfBones;
          mModelData.pkWorldPosOffset = worldPosOffset;
          mModelData.pkSkinMatOffset = skinMatOffset;
          if (mMousePick && mRenderData.rdApplicationMode == appMode::edit) {
            vkCmdPushConstants(mRenderData.rdCommandBuffer, mRenderData.rdAssimpSkinningMorphSelectionPipelineLayout,
              VK_SHADER_STAGE_VERTEX_BIT, 0, static_cast<uint32_t>(sizeof(VkPushConstants)), &mModelData);
          } else {
            vkCmdPushConstants(mRenderData.rdCommandBuffer, mRenderData.rdAssimpSkinningMorphPipelineLayout,
              VK_SHADER_STAGE_VERTEX_BIT, 0, static_cast<uint32_t>(sizeof(VkPushConstants)), &mModelData);
          }
          mRenderData.rdUploadToUBOTime += mUploadToUBOTimer.stop();

          model->drawInstancedMorphAnims(mRenderData, ranges, mMousePick);
        }

        worldPosOffset += numberOfInstances;
        skinMatOffset += numberOfInstances * numberOfBones;
      } else {
        /* non-animated models */
        if (mMousePick) {
          vkCmdBindPipeline(mRenderData.rdCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, mRenderData.rdAssimpSelectionPipeline);

          vkCmdBindDescriptorSets(mRenderData.rdCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
            mRenderData.rdAssimpSelectionPipelineLayout, 1, 1, &mRenderData.rdAssimpSelectionDescriptorSet, 0, nullptr);
        } else {
          vkCmdBindPipeline(mRenderData.rdCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, mRenderData.rdAssimpPipeline);

          vkCmdBindDescriptorSets(mRenderData.rdCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
            mRenderData.rdAssimpPipelineLayout, 1, 1, &mRenderData.rdAssimpDescriptorSet, 0, nullptr);
        }

        mUploadToUBOTimer.start();
        mModelData.pkWorldPosOffset = worldPosOffset;
        if (mMousePick) {
          vkCmdPushConstants(mRenderData.rdCommandBuffer, mRenderData.rdAssimpSelectionPipelineLayout,
            VK_SHADER_STAGE_VERTEX_BIT, 0, static_cast<uint32_t>(sizeof(VkPushConstants)), &mModelData);
        } else {
          vkCmdPushConstants(mRenderData.rdCommandBuffer, mRenderData.rdAssimpPipelineLayout,
            VK_SHADER_STAGE_VERTEX_BIT, 0, static_cast<uint32_t>(sizeof(VkPushConstants)), &mModelData);
        }
        mRenderData.rdUploadToUBOTime += mUploadToUBOTimer.stop();

        model->drawInstanced(mRenderData, ranges, mMousePick);

        worldPosOffset += numberOfInstances;
      }
    }
  }

  vkCmdEndRenderPass(mRenderData.rdCommandBuffer);

  bool ssaoReady = false;
  if (!mRenderData.rdSsaoSupported) {
    if (!mRenderData.rdSsaoStatus) mRenderData.rdSsaoStatus = "CACAO is not supported on this Vulkan device.";
  } else if (mRenderData.rdSsao.enabled) {
    mRenderData.rdSsaoStatus = nullptr;
    if (camSettings.csCamProjection != cameraProjection::perspective) {
      mRenderData.rdSsaoStatus = "CACAO requires a perspective camera.";
    } else if (mSsaoPass.prepare(mRenderData, sceneScissor.extent)) {
      ssaoReady = mSsaoPass.dispatch(mRenderData, mRenderData.rdCommandBuffer, sceneScissor, mMatrices.projectionMatrix);
    }
  }

  if (!CommandBuffer::end(mRenderData.rdCommandBuffer)) {
    Logger::log(1, "%s error: failed to end command buffer\n", __FUNCTION__);
    return false;
  }

  /* draw coordinate lines */
  mLineIndexCount = 0;
  mLineMesh->vertices.clear();

  /* Coordinate arrows */
  if (mRenderData.rdApplicationMode == appMode::edit) {
    //if (mModelInstCamData.micSelectedInstance > 0) {
    if (gameObjectHierarchy.selectedIndex != -1) {
      InstanceSettings instSettings = mModelInstCamData.micAssimpInstances.at(mModelInstCamData.micSelectedInstance)->getInstanceSettings();

      /* draw coordiante arrows at origin of selected instance */
      switch(mRenderData.rdInstanceEditMode) {
        case instanceEditMode::move:
          mCoordArrowsMesh = mCoordArrowsModel.getVertexData();
          break;
        case instanceEditMode::rotate:
          mCoordArrowsMesh = mRotationArrowsModel.getVertexData();
          break;
        case instanceEditMode::scale:
          mCoordArrowsMesh = mScaleArrowsModel.getVertexData();
          break;
      }

      mLineIndexCount += mCoordArrowsMesh.vertices.size();
      std::for_each(mCoordArrowsMesh.vertices.begin(), mCoordArrowsMesh.vertices.end(),
                    [=](auto &n) {
                      n.color /= 2.0f;
                      n.position = glm::quat(glm::radians(instSettings.isWorldRotation)) * n.position;
                      n.position += instSettings.isWorldPosition;
                    });
      mLineMesh->vertices.insert(mLineMesh->vertices.end(),
        mCoordArrowsMesh.vertices.begin(), mCoordArrowsMesh.vertices.end());
    }
  }

  if (mRenderData.rdApplicationMode == appMode::edit && mRenderData.rdDrawPointLightMarkers && !userInterface.mHideEditor) {
    for (const auto& light : mRenderData.rdPointLights) {
      const glm::vec3 markerColor = glm::max(light.color, glm::vec3(0.25f));
      for (int axis = 0; axis < 3; ++axis) {
        glm::vec3 offset(0.0f);
        offset[axis] = 0.25f;
        mLineMesh->vertices.emplace_back(light.position - offset, markerColor);
        mLineMesh->vertices.emplace_back(light.position + offset, markerColor);
      }
      mLineIndexCount += 6;
    }
  }

  /* debug for interaction */
  mInteractionTimer.start();
  drawInteractionDebug();
  mRenderData.rdInteractionTime += mInteractionTimer.stop();

  if (!CommandBuffer::reset(mRenderData.rdLineCommandBuffer, 0)) {
    Logger::log(1, "%s error: failed to reset line drawing command buffer\n", __FUNCTION__);
    return false;
  }

  if (!CommandBuffer::beginSingleShot(mRenderData.rdLineCommandBuffer)) {
    Logger::log(1, "%s error: failed to begin line drawing command buffer\n", __FUNCTION__);
    return false;
  }

  rpInfo.renderPass = mRenderData.rdLineRenderpass;
  rpInfo.framebuffer = mRenderData.rdFramebuffers.at(imageIndex);

  vkCmdBeginRenderPass(mRenderData.rdLineCommandBuffer, &rpInfo, VK_SUBPASS_CONTENTS_INLINE);

  vkCmdSetViewport(mRenderData.rdLineCommandBuffer, 0, 1, &sceneViewport);
  vkCmdSetScissor(mRenderData.rdLineCommandBuffer, 0, 1, &sceneScissor);
  if (ssaoReady) mSsaoPass.composite(mRenderData, mRenderData.rdLineCommandBuffer, sceneScissor);

  if (mLineIndexCount > 0) {
    mUploadToVBOTimer.start();
    VertexBuffer::uploadData(mRenderData, mLineVertexBuffer, *mLineMesh);
    mRenderData.rdUploadToVBOTime += mUploadToVBOTimer.stop();

    vkCmdBindPipeline(mRenderData.rdLineCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, mRenderData.rdLinePipeline);
    vkCmdSetLineWidth(mRenderData.rdLineCommandBuffer, 3.0f);

    vkCmdBindDescriptorSets(mRenderData.rdLineCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
      mRenderData.rdLinePipelineLayout, 0, 1, &mRenderData.rdLineDescriptorSet, 0, nullptr);

    VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(mRenderData.rdLineCommandBuffer, 0, 1, &mLineVertexBuffer.buffer, &offset);
    vkCmdDraw(mRenderData.rdLineCommandBuffer, static_cast<uint32_t>(mLineMesh->vertices.size()), 1, 0, 0);
  }

  if (mRenderData.rdDrawLevelWireframe ||
      mRenderData.rdDrawLevelOctree || mRenderData.rdDrawIKDebugLines ||
      mRenderData.rdDrawInstancePaths || mRenderData.rdDrawNeighborTriangles) {
    vkCmdBindPipeline(mRenderData.rdLineCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, mRenderData.rdLinePipeline);
    vkCmdSetLineWidth(mRenderData.rdLineCommandBuffer, 3.0f);

    vkCmdBindDescriptorSets(mRenderData.rdLineCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
      mRenderData.rdLinePipelineLayout, 0, 1, &mRenderData.rdLineDescriptorSet, 0, nullptr);
  }

  const bool entryLevelDebug = !mActivePlayLevels || mActivePlayLevels->entry;
  if (entryLevelDebug && mRenderData.rdDrawLevelWireframe && !mLevelWireframeMesh->vertices.empty()) {
    VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(mRenderData.rdLineCommandBuffer, 0, 1, &mLevelWireframeVertexBuffer.buffer, &offset);
    vkCmdDraw(mRenderData.rdLineCommandBuffer, static_cast<uint32_t>(mLevelWireframeMesh->vertices.size()), 1, 0, 0);
  }

  if (entryLevelDebug && mRenderData.rdDrawLevelOctree && !mLevelOctreeMesh->vertices.empty()) {
    VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(mRenderData.rdLineCommandBuffer, 0, 1, &mLevelOctreeVertexBuffer.buffer, &offset);
    vkCmdDraw(mRenderData.rdLineCommandBuffer, static_cast<uint32_t>(mLevelOctreeMesh->vertices.size()), 1, 0, 0);
  }

  if (mRenderData.rdDrawIKDebugLines && !mIKFootPointMesh->vertices.empty()) {
    VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(mRenderData.rdLineCommandBuffer, 0, 1, &mIKLinesVertexBuffer.buffer, &offset);
    vkCmdDraw(mRenderData.rdLineCommandBuffer, static_cast<uint32_t>(mIKFootPointMesh->vertices.size()), 1, 0, 0);
  }

  if (mRenderData.rdDrawInstancePaths && !mInstancePathMesh->vertices.empty()) {
    VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(mRenderData.rdLineCommandBuffer, 0, 1, &mInstancePathVertexBuffer.buffer, &offset);
    vkCmdDraw(mRenderData.rdLineCommandBuffer, static_cast<uint32_t>(mInstancePathMesh->vertices.size()), 1, 0, 0);
  }

  if (mRenderData.rdDrawNeighborTriangles && !mLevelGroundNeighborsMesh->vertices.empty()) {
    VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(mRenderData.rdLineCommandBuffer, 0, 1, &mGroundMeshNeighborVertexBuffer.buffer, &offset);
    vkCmdDraw(mRenderData.rdLineCommandBuffer, static_cast<uint32_t>(mLevelGroundNeighborsMesh->vertices.size()), 1, 0, 0);
  }

  drawPhysXContactTriangles();

  mLevelGroundNeighborUpdateTimer.start();
  if (entryLevelDebug && mRenderData.rdDrawGroundTriangles) {
    vkCmdBindPipeline(mRenderData.rdLineCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, mRenderData.rdGroundMeshPipeline);

    vkCmdBindDescriptorSets(mRenderData.rdLineCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
      mRenderData.rdLinePipelineLayout, 0, 1, &mRenderData.rdGroundMeshDescriptorSet, 0, nullptr);

    VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(mRenderData.rdLineCommandBuffer, 0, 1, &mGroundMeshVertexBuffer.buffer, &offset);
    vkCmdDraw(mRenderData.rdLineCommandBuffer, mGroundMeshVertexCount, 1, 0, 0);
  }
  mRenderData.rdLevelGroundNeighborUpdateTime += mLevelGroundNeighborUpdateTimer.stop();

  mPhysXPreviewTimer.start();
  drawPhysXColliderPreview();
  drawAudioPreview();
  const auto debugBatch = playing ? mScriptRuntime.SampleDebugDraw(
      mRenderData.rdDrawScriptDebug ? mRenderData.rdScriptDebugCategories : 0) : scripting::ScriptDebugDraw::Batch{};
  if (playing) drawScriptDebug(debugBatch);
  mRenderData.rdPhysXPreviewTime = mPhysXPreviewTimer.stop();
  if (playing) mScriptRuntime.UpdateUIBindings();
  updateGameUIPointer(sceneScissor, playing);
  if (playing) mGameUIRenderer.Draw(mRenderData.rdLineCommandBuffer, sceneScissor, imageIndex, mPlayGameUI, mGameUIPointer, mGameUIFocus, mGameUIDropdown);

  vkCmdEndRenderPass(mRenderData.rdLineCommandBuffer);

  if (!CommandBuffer::end(mRenderData.rdLineCommandBuffer)) {
    Logger::log(1, "%s error: failed to end line drawing command buffer\n", __FUNCTION__);
    return false;
  }

  /* behavior update */
  mBehviorTimer.start();
  if (!gameplayPaused) activeBehaviors().update(gameplayDelta);
  mRenderData.rdBehaviorTime += mBehviorTimer.stop();


  /* imGui overlay */
  mUIGenerateTimer.start();
  if (!mStandaloneGame || !playing) {
    userInterface.createFrame();
    if (playing) drawScriptDebugLabels(debugBatch, sceneScissor);
    if (!playing) {
      userInterface.hideMouse(mMouseLock);
      userInterface.createSettingsWindow();
    }
    userInterface.createStatusBar();
  }
  mRenderData.rdUIGenerateTime += mUIGenerateTimer.stop();

  /* only loaded data right now */
  if (mRenderData.rdApplicationMode == appMode::edit && mGraphEditor->getShowEditor()) {
    mGraphEditor->updateGraphNodes(deltaTime);
    mGraphEditor->createNodeEditorWindow(mRenderData, mModelInstCamData);
  }

  if (mRenderData.rdApplicationMode == appMode::edit && !mMouseLock) {
    userInterface.drawPrefabViewportDrop(mMatrices.projectionMatrix * mMatrices.viewMatrix,
        glm::vec2(x0, y0), glm::vec2(sceneWidth, sceneHeight));
  }

  /* use separate ImGui render pass (with VK_ATTACHMENT_LOAD_OP_LOAD) to avoid renderpass incomatibilities */
  if (!CommandBuffer::reset(mRenderData.rdImGuiCommandBuffer, 0)) {
    Logger::log(1, "%s error: failed to reset ImGui command buffer\n", __FUNCTION__);
    return false;
  }

  if (!CommandBuffer::beginSingleShot(mRenderData.rdImGuiCommandBuffer)) {
    Logger::log(1, "%s error: failed to begin ImGui command buffer\n", __FUNCTION__);
    return false;
  }

  rpInfo.renderPass = mRenderData.rdImGuiRenderpass;
  rpInfo.framebuffer = mRenderData.rdFramebuffers.at(imageIndex);

  vkCmdBeginRenderPass(mRenderData.rdImGuiCommandBuffer, &rpInfo, VK_SUBPASS_CONTENTS_INLINE);

  vkCmdSetViewport(mRenderData.rdImGuiCommandBuffer, 0, 1, &sceneViewport);
  vkCmdSetScissor(mRenderData.rdImGuiCommandBuffer, 0, 1, &sceneScissor);

  mUIDrawTimer.start();
  if (!mStandaloneGame || !playing) userInterface.render();
  mRenderData.rdUIDrawTime = mUIDrawTimer.stop();

  vkCmdEndRenderPass(mRenderData.rdImGuiCommandBuffer);

  if (!CommandBuffer::end(mRenderData.rdImGuiCommandBuffer)) {
    Logger::log(1, "%s error: failed to end ImGui command buffer\n", __FUNCTION__);
    return false;
  }

  /* submit command buffer */
  VkSubmitInfo submitInfo{};
  submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;

  /* compute shader: contine if vertex input ready
   * vertex shader: wait for color attachment output ready */
  //std::vector<VkSemaphore> waitSemaphores = { mRenderData.rdComputeSemaphore, mRenderData.rdPresentSemaphore };
  //std::vector<VkPipelineStageFlags> waitStages = { VK_PIPELINE_STAGE_VERTEX_INPUT_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT };

  std::vector<VkSemaphore> waitSemaphores = { mRenderData.rdPresentSemaphore };
  std::vector<VkPipelineStageFlags> waitStages = { VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT };
  submitInfo.pWaitDstStageMask = waitStages.data();

  submitInfo.waitSemaphoreCount = static_cast<uint32_t>(waitSemaphores.size());
  submitInfo.pWaitSemaphores = waitSemaphores.data();

  const auto presentReady = mRenderData.rdPresentReady.at(imageIndex);
  std::vector<VkSemaphore> signalSemaphores = { presentReady, mRenderData.rdGraphicSemaphore };

  submitInfo.signalSemaphoreCount = static_cast<uint32_t>(signalSemaphores.size());
  submitInfo.pSignalSemaphores = signalSemaphores.data();

  std::vector<VkCommandBuffer> commandBuffers =
    { mRenderData.rdCommandBuffer, mRenderData.rdLineCommandBuffer, mRenderData.rdImGuiCommandBuffer };

  submitInfo.commandBufferCount = static_cast<uint32_t>(commandBuffers.size());
  submitInfo.pCommandBuffers = commandBuffers.data();

  result = vkQueueSubmit(mRenderData.rdGraphicsQueue, 1, &submitInfo, mRenderData.rdRenderFence);
  if (result != VK_SUCCESS) {
    Logger::log(1, "%s error: failed to submit draw command buffer (%i)\n", __FUNCTION__, result);
    return false;
  }

  /* we must wait for the image to be created before we can pick  */
  if (mRenderData.rdApplicationMode == appMode::edit) {
    if (mMousePick) {
      /* wait for queue to be idle */
      vkQueueWaitIdle(mRenderData.rdGraphicsQueue);

      float selectedInstanceId = SelectionFramebuffer::getPixelValueFromPos(mRenderData, mMouseXPos, mMouseYPos);
      gameObjectHierarchy.selectedIndex = -1;
      mModelInstCamData.micSelectedInstance = 0;
      if (selectedInstanceId > 0.0f && selectedInstanceId < mModelInstCamData.micAssimpInstances.size()) {
        mModelInstCamData.micSelectedInstance = static_cast<int>(selectedInstanceId);
        const auto& instance = mModelInstCamData.micAssimpInstances[mModelInstCamData.micSelectedInstance];
        const auto& objects = gameObjectHierarchy.gameObjects;
        const auto selected = std::find_if(objects.begin(), objects.end(), [&](const GameObject& object) {
          return object.instance == instance;
        });
        if (selected != objects.end()) {
          gameObjectHierarchy.selectedIndex = static_cast<int>(selected - objects.begin());
        }
      }
      mModelInstCamData.micSettingsContainer->applySelectInstance(mModelInstCamData.micSelectedInstance, mSavedSelectedInstanceId);
      mMousePick = false;
    }
  }

  /* trigger swapchain image presentation */
  VkPresentInfoKHR presentInfo{};
  presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
  presentInfo.waitSemaphoreCount = 1;
  presentInfo.pWaitSemaphores = &presentReady;

  presentInfo.swapchainCount = 1;
  presentInfo.pSwapchains = &mRenderData.rdVkbSwapchain.swapchain;

  presentInfo.pImageIndices = &imageIndex;

  result = vkQueuePresentKHR(mRenderData.rdPresentQueue, &presentInfo);
  if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR) {
    return recreateSwapchain();
  } else {
    if (result != VK_SUCCESS) {
      Logger::log(1, "%s error: failed to present swapchain image\n", __FUNCTION__);
      return false;
    }
  }

  return true;
}

void VkRenderer::cleanup() {
  if (mRenderData.rdApplicationMode == appMode::play) setAppMode(appMode::edit);
  else mScriptRuntime.Stop();
  mPhysX.clear();
  VkResult result = vkDeviceWaitIdle(mRenderData.rdVkbDevice.device);
  if (result != VK_SUCCESS) {
    Logger::log(1, "%s fatal error: could not wait for device idle (error: %i)\n", __FUNCTION__, result);
    return;
  }

  releaseRetiredPlayLevels();
  mSsaoPass.cleanup(mRenderData);

  /* delete models and levels to destroy Vulkan objects */
  for (const auto& model : mModelInstCamData.micModelList) {
    model->cleanup(mRenderData);
  }

  for (const auto& model : mModelInstCamData.micPendingDeleteAssimpModels) {
    model->cleanup(mRenderData);
  }

  for (const auto& level : mModelInstCamData.micLevels) {
    level->cleanup(mRenderData);
  }

  for (const auto& level : mModelInstCamData.micPendingDeleteAssimpLevels) {
    level->cleanup(mRenderData);
  }

  userInterface.cleanup();

  SyncObjects::cleanup(mRenderData);
  CommandBuffer::cleanup(mRenderData, mRenderData.rdCommandPool, mRenderData.rdCommandBuffer);
  CommandBuffer::cleanup(mRenderData, mRenderData.rdCommandPool, mRenderData.rdImGuiCommandBuffer);
  CommandBuffer::cleanup(mRenderData, mRenderData.rdCommandPool, mRenderData.rdLineCommandBuffer);
  CommandBuffer::cleanup(mRenderData, mRenderData.rdComputeCommandPool, mRenderData.rdComputeCommandBuffer);
  CommandPool::cleanup(mRenderData, mRenderData.rdCommandPool);
  CommandPool::cleanup(mRenderData, mRenderData.rdComputeCommandPool);

  VertexBuffer::cleanup(mRenderData, mLineVertexBuffer);
#ifdef GAMEENGINE_PHYSX
  VertexBuffer::cleanup(mRenderData, mAudioPreviewBuffer);
  VertexBuffer::cleanup(mRenderData, mPhysXBoundaryVertexBuffer);
  VertexBuffer::cleanup(mRenderData, mPhysXContactTriangleVertexBuffer);
#endif
  VertexBuffer::cleanup(mRenderData, mLevelOctreeVertexBuffer);
  VertexBuffer::cleanup(mRenderData, mLevelWireframeVertexBuffer);
  VertexBuffer::cleanup(mRenderData, mIKLinesVertexBuffer);
  VertexBuffer::cleanup(mRenderData, mGroundMeshVertexBuffer);
  VertexBuffer::cleanup(mRenderData, mGroundMeshNeighborVertexBuffer);
  VertexBuffer::cleanup(mRenderData, mInstancePathVertexBuffer);
  VertexBuffer::cleanup(mRenderData, mSkyboxBuffer);

  Framebuffer::cleanup(mRenderData);
  SelectionFramebuffer::cleanup(mRenderData);

  SkinningPipeline::cleanup(mRenderData, mRenderData.rdAssimpPipeline);
  SkinningPipeline::cleanup(mRenderData, mRenderData.rdAssimpSkinningPipeline);
  SkinningPipeline::cleanup(mRenderData, mRenderData.rdAssimpSelectionPipeline);
  SkinningPipeline::cleanup(mRenderData, mRenderData.rdAssimpSkinningSelectionPipeline);
  SkinningPipeline::cleanup(mRenderData, mRenderData.rdAssimpSkinningMorphPipeline);
  SkinningPipeline::cleanup(mRenderData, mRenderData.rdAssimpSkinningMorphSelectionPipeline);
  SkinningPipeline::cleanup(mRenderData, mRenderData.rdAssimpLevelPipeline);
  cleanupScriptDebug();
  mGameUIRenderer.Cleanup();
  LinePipeline::cleanup(mRenderData, mRenderData.rdLinePipeline);
#ifdef GAMEENGINE_PHYSX
  LinePipeline::cleanup(mRenderData, mRenderData.rdPhysXOverlayPipeline);
  LinePipeline::cleanup(mRenderData, mRenderData.rdPhysXContactTrianglePipeline);
#endif
  GroundMeshPipeline::cleanup(mRenderData, mRenderData.rdGroundMeshPipeline);
  SkyboxPipeline::cleanup(mRenderData, mRenderData.rdSkyboxPipeline);

  ComputePipeline::cleanup(mRenderData, mRenderData.rdAssimpComputeTransformPipeline);
  ComputePipeline::cleanup(mRenderData, mRenderData.rdAssimpComputeHeadMoveTransformPipeline);
  ComputePipeline::cleanup(mRenderData, mRenderData.rdAssimpComputeMatrixMultPipeline);

  PipelineLayout::cleanup(mRenderData, mRenderData.rdAssimpPipelineLayout);
  PipelineLayout::cleanup(mRenderData, mRenderData.rdAssimpSkinningPipelineLayout);
  PipelineLayout::cleanup(mRenderData, mRenderData.rdAssimpComputeTransformaPipelineLayout);
  PipelineLayout::cleanup(mRenderData, mRenderData.rdAssimpComputeMatrixMultPipelineLayout);
  PipelineLayout::cleanup(mRenderData, mRenderData.rdAssimpSelectionPipelineLayout);
  PipelineLayout::cleanup(mRenderData, mRenderData.rdAssimpSkinningSelectionPipelineLayout);
  PipelineLayout::cleanup(mRenderData, mRenderData.rdAssimpSkinningMorphPipelineLayout);
  PipelineLayout::cleanup(mRenderData, mRenderData.rdAssimpSkinningMorphSelectionPipelineLayout);
  PipelineLayout::cleanup(mRenderData, mRenderData.rdAssimpLevelPipelineLayout);
  PipelineLayout::cleanup(mRenderData, mRenderData.rdLinePipelineLayout);
  PipelineLayout::cleanup(mRenderData, mRenderData.rdGroundMeshPipelineLayout);
  PipelineLayout::cleanup(mRenderData, mRenderData.rdSkyboxPipelineLayout);

  Renderpass::cleanup(mRenderData, mRenderData.rdLevelRenderpass);
  SecondaryRenderpass::cleanup(mRenderData, mRenderData.rdRenderpass);
  SecondaryRenderpass::cleanup(mRenderData, mRenderData.rdImGuiRenderpass);
  SecondaryRenderpass::cleanup(mRenderData, mRenderData.rdLineRenderpass);
  SelectionRenderpass::cleanup(mRenderData);

  UniformBuffer::cleanup(mRenderData, mPerspectiveViewMatrixUBO);
  ShaderStorageBuffer::cleanup(mRenderData, mShaderTRSMatrixBuffer);
  ShaderStorageBuffer::cleanup(mRenderData, mPerInstanceAnimDataBuffer);
  ShaderStorageBuffer::cleanup(mRenderData, mShaderModelRootMatrixBuffer);
  ShaderStorageBuffer::cleanup(mRenderData, mShaderBoneMatrixBuffer);
  ShaderStorageBuffer::cleanup(mRenderData, mInstanceAppearanceBuffer);
  ShaderStorageBuffer::cleanup(mRenderData, mFaceAnimPerInstanceDataBuffer);
  ShaderStorageBuffer::cleanup(mRenderData, mShaderLevelRootMatrixBuffer);
  ShaderStorageBuffer::cleanup(mRenderData, mIKBoneMatrixBuffer);
  ShaderStorageBuffer::cleanup(mRenderData, mIKTRSMatrixBuffer);

  Texture::cleanup(mRenderData, mSkyboxTexture);
  for (auto& skybox : mRetiredSkyboxes) Texture::cleanup(mRenderData, skybox);
  mRetiredSkyboxes.clear();

  vkFreeDescriptorSets(mRenderData.rdVkbDevice.device, mRenderData.rdDescriptorPool, 1,
    &mRenderData.rdAssimpDescriptorSet);
  vkFreeDescriptorSets(mRenderData.rdVkbDevice.device, mRenderData.rdDescriptorPool, 1,
    &mRenderData.rdAssimpSkinningDescriptorSet);
  vkFreeDescriptorSets(mRenderData.rdVkbDevice.device, mRenderData.rdDescriptorPool, 1,
    &mRenderData.rdAssimpComputeTransformDescriptorSet);
  vkFreeDescriptorSets(mRenderData.rdVkbDevice.device, mRenderData.rdDescriptorPool, 1,
    &mRenderData.rdAssimpComputeMatrixMultDescriptorSet);
  vkFreeDescriptorSets(mRenderData.rdVkbDevice.device, mRenderData.rdDescriptorPool, 1,
    &mRenderData.rdAssimpSelectionDescriptorSet);
  vkFreeDescriptorSets(mRenderData.rdVkbDevice.device, mRenderData.rdDescriptorPool, 1,
    &mRenderData.rdAssimpSkinningSelectionDescriptorSet);
  vkFreeDescriptorSets(mRenderData.rdVkbDevice.device, mRenderData.rdDescriptorPool, 1,
    &mRenderData.rdAssimpSkinningMorphDescriptorSet);
  vkFreeDescriptorSets(mRenderData.rdVkbDevice.device, mRenderData.rdDescriptorPool, 1,
    &mRenderData.rdAssimpSkinningMorphSelectionDescriptorSet);
  vkFreeDescriptorSets(mRenderData.rdVkbDevice.device, mRenderData.rdDescriptorPool, 1,
    &mRenderData.rdAssimpLevelDescriptorSet);
  vkFreeDescriptorSets(mRenderData.rdVkbDevice.device, mRenderData.rdDescriptorPool, 1,
    &mRenderData.rdLineDescriptorSet);
  vkFreeDescriptorSets(mRenderData.rdVkbDevice.device, mRenderData.rdDescriptorPool, 1,
    &mRenderData.rdGroundMeshDescriptorSet);
  vkFreeDescriptorSets(mRenderData.rdVkbDevice.device, mRenderData.rdDescriptorPool, 1,
    &mRenderData.rdSkyboxDescriptorSet);
  vkFreeDescriptorSets(mRenderData.rdVkbDevice.device, mRenderData.rdDescriptorPool, 1,
    &mRenderData.rdAssimpComputeIKDescriptorSet);

  vkDestroyDescriptorSetLayout(mRenderData.rdVkbDevice.device, mRenderData.rdAssimpDescriptorLayout, nullptr);
  vkDestroyDescriptorSetLayout(mRenderData.rdVkbDevice.device, mRenderData.rdAssimpSkinningDescriptorLayout, nullptr);
  vkDestroyDescriptorSetLayout(mRenderData.rdVkbDevice.device, mRenderData.rdAssimpTextureDescriptorLayout, nullptr);
  vkDestroyDescriptorSetLayout(mRenderData.rdVkbDevice.device, mRenderData.rdAssimpComputeTransformDescriptorLayout, nullptr);
  vkDestroyDescriptorSetLayout(mRenderData.rdVkbDevice.device, mRenderData.rdAssimpComputeTransformPerModelDescriptorLayout, nullptr);
  vkDestroyDescriptorSetLayout(mRenderData.rdVkbDevice.device, mRenderData.rdAssimpComputeMatrixMultDescriptorLayout, nullptr);
  vkDestroyDescriptorSetLayout(mRenderData.rdVkbDevice.device, mRenderData.rdAssimpComputeMatrixMultPerModelDescriptorLayout, nullptr);
  vkDestroyDescriptorSetLayout(mRenderData.rdVkbDevice.device, mRenderData.rdAssimpSelectionDescriptorLayout, nullptr);
  vkDestroyDescriptorSetLayout(mRenderData.rdVkbDevice.device, mRenderData.rdAssimpSkinningSelectionDescriptorLayout, nullptr);
  vkDestroyDescriptorSetLayout(mRenderData.rdVkbDevice.device, mRenderData.rdAssimpSkinningMorphDescriptorLayout, nullptr);
  vkDestroyDescriptorSetLayout(mRenderData.rdVkbDevice.device, mRenderData.rdAssimpSkinningMorphSelectionDescriptorLayout, nullptr);
  vkDestroyDescriptorSetLayout(mRenderData.rdVkbDevice.device, mRenderData.rdAssimpSkinningMorphPerModelDescriptorLayout, nullptr);
  vkDestroyDescriptorSetLayout(mRenderData.rdVkbDevice.device, mRenderData.rdAssimpLevelDescriptorLayout, nullptr);
  vkDestroyDescriptorSetLayout(mRenderData.rdVkbDevice.device, mRenderData.rdLineDescriptorLayout, nullptr);
  vkDestroyDescriptorSetLayout(mRenderData.rdVkbDevice.device, mRenderData.rdGroundMeshDescriptorLayout, nullptr);
  vkDestroyDescriptorSetLayout(mRenderData.rdVkbDevice.device, mRenderData.rdSkyboxDescriptorLayout, nullptr);

  vkDestroyDescriptorPool(mRenderData.rdVkbDevice.device, mRenderData.rdDescriptorPool, nullptr);

  vkDestroyImageView(mRenderData.rdVkbDevice.device, mRenderData.rdSceneNormalView, nullptr);
  vmaDestroyImage(mRenderData.rdAllocator, mRenderData.rdSceneNormalImage, mRenderData.rdSceneNormalAlloc);

  vkDestroyImageView(mRenderData.rdVkbDevice.device, mRenderData.rdDepthImageView, nullptr);
  vmaDestroyImage(mRenderData.rdAllocator, mRenderData.rdDepthImage, mRenderData.rdDepthImageAlloc);

  vkDestroyImageView(mRenderData.rdVkbDevice.device, mRenderData.rdSelectionImageView, nullptr);
  vmaDestroyImage(mRenderData.rdAllocator, mRenderData.rdSelectionImage, mRenderData.rdSelectionImageAlloc);

  vmaDestroyAllocator(mRenderData.rdAllocator);

  mRenderData.rdVkbSwapchain.destroy_image_views(mRenderData.rdSwapchainImageViews);
  vkb::destroy_swapchain(mRenderData.rdVkbSwapchain);

  vkb::destroy_device(mRenderData.rdVkbDevice);
  vkb::destroy_surface(mRenderData.rdVkbInstance.instance, mSurface);
  vkb::destroy_instance(mRenderData.rdVkbInstance);

  Logger::log(1, "%s: Vulkan renderer destroyed\n", __FUNCTION__);
}
