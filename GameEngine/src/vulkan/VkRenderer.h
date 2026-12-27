/* Vulkan renderer */
#pragma once
#include <bitset>

#include <list>

#include <vector>
#include <string>
#include <cstdint>
#include <memory>
#include <map>
#include <chrono>
#include <random>
#include <filesystem>

#include <glm/glm.hpp>

/* Vulkan also before GLFW */
#include <vulkan/vulkan.h>
#include <GLFW/glfw3.h>

#include <VkBootstrap.h>
#include <vk_mem_alloc.h>

#include "../tools/Timer.h"
#include "Texture.h"
#include "UniformBuffer.h"
#include "SsaoPass.h"
#include "VertexBuffer.h"
#include "ShaderStorageBuffer.h"
#include "../tools/CameraSettings.h"
#include "../model/ModelSettings.h"
#include "../model/CoordArrowsModel.h"
#include "../model/RotationArrowsModel.h"
#include "../model/ScaleArrowsModel.h"
#include "../model/AssimpModel.h"
#include "../model/AssimpInstance.h"
#include "../model/PhysXWorld.h"
#include "../tools/PlayCameras.h"
#include "../scripting/ScriptRuntime.h"
#include "../scripting/ProjectScripts.h"
#include "../model/PhysXBoundaryModel.h"
#include "../octree/Octree.h"
#include "../octree/BoundingBox3D.h"
#include "../octree/TriangleOctree.h"
#include "../graphnodes/GraphEditor.h"
#include "../model/SingleInstanceBehavior.h"
#include "../model/BehaviorManager.h"
#include "../vulkan/Callbacks.h"
#include "../model/AssimpLevel.h"
#include "../tools/IKSolver.h"
#include "../tools/PathFinder.h"
#include "../tools/GroundNavigation.h"
#include "../model/SkyboxModel.h"

#include "VkRenderData.h"
#include "GameUIRenderer.h"
#include "ModelInstanceCamData.h"

#include "Callbacks.h"

class VkRenderer {
  public:
    std::set<std::pair<int, int>> getPhysXTriggerOverlaps() const { return mPhysX.getTriggerOverlaps(); }
    std::optional<PhysXSceneQueryHit> raycastSceneShapes(const glm::vec3& origin, const glm::vec3& direction,
                                                         float distance, const AssimpInstance* ignore = nullptr) const;
    std::optional<PhysXHitZoneHit> raycastHitZones(const glm::vec3& origin, const glm::vec3& direction,
                                                  float distance, const AssimpInstance* ignore = nullptr) const;
    VkRenderer(GLFWwindow *window);
    ~VkRenderer();
    void attachAudio(AudioManager& audio);
    bool launchGame(std::string config);

    bool init(unsigned int width, unsigned int height);
    void setSize(unsigned int width, unsigned int height);

    bool draw(float deltaTime);

    void handleKeyEvents(int key, int scancode, int action, int mods);
    void handleCharacter(char32_t codepoint);
    void handleMouseButtonEvents(int button, int action, int mods);
    void handleMousePositionEvents(double xPos, double yPos);
    void handleMouseWheelEvents(double xOffset, double yOffset);
    void handleWindowFocus(bool focused);

    void addNullModelAndInstance();
    void removeAllModelsAndInstances();

    bool hasModel(std::string modelFileName);
    std::shared_ptr<AssimpModel> getModel(std::string modelFileName);
    bool addModel(std::string modelFileName, bool addInitialInstance = true, bool withUndo = true);
    void addExistingModel(std::shared_ptr<AssimpModel> model, int indexPos);
    void deleteModel(std::string modelFileName, bool withUnd = true);

    std::shared_ptr<AssimpInstance> addInstance(std::shared_ptr<AssimpModel> model, bool withUndo = true, std::string_view sceneObjectId = {});
    void addExistingInstance(std::shared_ptr<AssimpInstance> instance, int indexPos, int indexPerModelPos);
    void addInstances(std::shared_ptr<AssimpModel> model, int numInstances);
    void deleteInstance(std::shared_ptr<AssimpInstance> instance, bool withUndo = true);
    void cloneInstance(std::shared_ptr<AssimpInstance> instance);
    void cloneInstances(std::shared_ptr<AssimpInstance> instance, int numClones);
    std::shared_ptr<AssimpInstance> getInstanceById(int instanceId);

    void centerInstance(std::shared_ptr<AssimpInstance> instance);

    void addBehavior(std::shared_ptr<AssimpInstance> instance, std::shared_ptr<SingleInstanceBehavior> behavior);
    void delBehavior(std::shared_ptr<AssimpInstance> instance);
    void postDelNodeTree(std::string nodeTreeName);
    void updateInstanceSettings(std::shared_ptr<AssimpInstance> instance, graphNodeType nodeType, instanceUpdateType updateType, nodeCallbackVariant data, bool extraSetting);
    void addBehaviorEvent(std::shared_ptr<AssimpInstance> instance, nodeEvent event);

    void addModelBehavior(std::string modelName, std::shared_ptr<SingleInstanceBehavior> behavior);
    void delModelBehavior(std::string modelName);

    bool hasLevel(std::string levelFileName);
    std::shared_ptr<AssimpLevel> getLevel(std::string levelFileName);
    bool addLevel(std::string levelFileName, bool updateVertexData = true);
    void deleteLevel(std::string levelFileName);

    void addNullLevel();

    void requestExitApplication();
    void doExitApplication();

    ModelInstanceCamData& getModInstCamData();

    std::shared_ptr<BoundingBox3D> getWorldBoundaries();

    void cleanup();

  private:
    PhysXWorld mPhysX;
    PlayCameras mPlayCameras;
    std::shared_ptr<Camera> activeRenderCamera() const;
    scripting::ProjectScripts mProjectScripts{std::filesystem::current_path()};
    std::vector<std::shared_ptr<AssimpInstance>> mPlayEntryInstances;
    decltype(ModelInstanceCamData::micAssimpInstancesPerModel) mPlayEntryPerModel;
    std::map<const void*, std::shared_ptr<AssimpInstance>> mScriptHiddenInstances;
    int mPlayEntrySelection = 0;
    TimeOfDayLightParameters mPlayEntryLighting{};
    std::shared_ptr<BehaviorManager> mPlayBehaviors;
    BehaviorManager& activeBehaviors();
    scripting::ScriptInputState mScriptInput;
    glm::vec2 mPreviousScriptMouse{0.0f};
    bool mHaveScriptMouse = false;
    scripting::InputActions mInputActions;
    std::vector<scripting::DigitalInputChange> mActionChanges;
    glm::vec2 mActionScroll{0};
    bool scriptActionsEnabled() const;
    bool isScriptActionKey(int key) const;
    void recordActionChange(scripting::InputDevice device, int code, int action);
    scripting::ScriptWorld makeScriptWorld();
    struct ResolvedPrefab { std::shared_ptr<AssimpModel> model; InstanceSettings settings; };
    struct PlayPrefabTree {
      std::vector<ResolvedPrefab> nodes;
      std::vector<std::optional<std::size_t>> parents;
    };
    std::optional<scripting::PreparedScriptPrefab> preparePlayPrefabGroup(PlayPrefabTree group);
    using PlayPrefabFactory = std::function<std::optional<scripting::PreparedScriptPrefab>(std::string_view,
        std::optional<glm::vec3>, std::optional<glm::vec3>)>;
    PlayPrefabFactory capturePlayPrefabs();
    struct SceneCamera { CameraSettings settings; std::size_t target = 0; }; // 1-based object index
    struct PlayLevelSet;
    struct SceneSnapshot {
      std::shared_ptr<const PlayLevelSet> levels; // Null retains the editor's existing level data.
      std::vector<ResolvedPrefab> objects;
      std::vector<SceneCamera> cameras;
      game_ui::Document ui;
      std::shared_ptr<const SoundAssetMap> soundAssets;
      int controlled = 0, selectedCamera = 0;
    };
    game_ui::Document mPlayGameUI;
    GameUIRenderer mGameUIRenderer;
    game_ui::Pointer mGameUIPointer;
    game_ui::Focus mGameUIFocus;
    game_ui::DropdownState mGameUIDropdown;
    bool openGameUIDropdown(std::string_view id);
    std::bitset<GLFW_KEY_LAST + 1> mGameUICapturedKeys;
    game_ui::Rect mGameUIPointerViewport;
    std::vector<game_ui::Element> mGameUIPointerLayout;
    unsigned mGameUICapturedButtons = 0;
    bool mGameUICursor = false, mStandaloneGame = false;
    void cancelGameUIPointer();
    bool gameUIMouseAvailable() const;
    bool gameUIBlocksScroll(double horizontalSteps, double verticalSteps);
    void updateGameUIPointer(VkRect2D, bool playing);
    void applyGameUIScrollDrag(const game_ui::PointerResult&);
    bool gameUIMouseButton(int, int);
    bool gameUIKey(int key, int action, int mods);
    std::string_view focusedGameUITextInput() const;
    bool activateGameUIFocus(std::optional<bool> sliderIncrease);
    void routeGameUIGamepads(scripting::InputDevices&);
    std::array<game_ui::PadCapture, scripting::MaxGamepads> mGameUIPads;
    bool gameUIOwnsKey(int key) const;
    glm::vec2 gameUIPixel(double x, double y) const;
    std::map<std::string, SceneSnapshot, std::less<>> mScriptScenes;
    using ResidentModelAssets = std::map<std::string, std::shared_ptr<AssimpModel>, std::less<>>;
    ResidentModelAssets residentModelAssets(const std::filesystem::path& project);
    std::shared_ptr<const PlayLevelSet> preparePlayLevelSet(const decltype(ModelInstanceCamData::micLevels)& levels, bool entry);
    void restorePlayLevels();
    void retireImportedPlayLevels();
    void releaseRetiredPlayLevels();
    std::list<std::shared_ptr<AssimpLevel>> mImportedPlayLevels, mRetiredPlayLevels;
    void captureScriptScenes();
    std::optional<scripting::PreparedScriptScene> prepareScriptScene(std::string_view name);
    scripting::ScriptScenePreparation beginScriptScenePreparation(std::string_view name);
    std::optional<ResolvedPrefab> resolvePrefab(std::string_view reference, const std::filesystem::path& project, bool loadMissingModel = false);
    bool createPrefab(const std::shared_ptr<AssimpInstance>& instance, std::string_view name, std::string_view reference, bool includeChildren);
    bool instantiateEditorPrefab(std::string_view reference, std::optional<glm::vec3> position);
    struct EditorPrefabRequest {
      std::string reference;
      std::uint64_t projectRevision, sceneRevision;
      std::optional<glm::vec3> position; // Set for viewport drops (resident-model-only).
    };
    std::optional<EditorPrefabRequest> mEditorPrefabRequest;
    struct EditorPrefabLinkRequest {
      std::weak_ptr<AssimpInstance> instance;
      ModelInstanceCamData::PrefabLinkEdit edit;
      PrefabInstanceLink link;
      std::uint64_t projectRevision, sceneRevision;
    };
    std::optional<EditorPrefabLinkRequest> mEditorPrefabLinkRequest;
    void flushEditorPrefabLinkEdit();
    std::optional<InstanceSettings> prefabAssetSettings(AssimpInstance& instance);
    void sampleScriptInput();
    scripting::ScriptRuntime mScriptRuntime; // Destroyed before the project DLL.
    bool mFirstPlayFrame = false;
    bool mPlayAfterScriptBuild = false;
    VkRenderData mRenderData{};
    ModelInstanceCamData mModelInstCamData{};

    Timer mFrameTimer{};
    Timer mMatrixGenerateTimer{};
    Timer mUploadToVBOTimer{};
    Timer mUploadToUBOTimer{};
    Timer mDownloadFromUBOTimer{};
    Timer mUIGenerateTimer{};
    Timer mUIDrawTimer{};
    Timer mPhysXPreviewTimer{};
    Timer mPhysXStepTimer{};
    Timer mBehviorTimer{};
    Timer mInteractionTimer{};
    Timer mFaceAnimTimer{};
    Timer mIKTimer{};
    Timer mLevelGroundNeighborUpdateTimer{};
    Timer mPathFindingTimer{};

    VkPushConstants mModelData{};
    VkComputePushConstants mComputeModelData{};
    VkUniformBufferData mPerspectiveViewMatrixUBO{};
    SsaoPass mSsaoPass;
    VkVertexBufferData mLineVertexBuffer{};
    VkVertexBufferData mLevelOctreeVertexBuffer{};
    VkVertexBufferData mLevelWireframeVertexBuffer{};
    VkVertexBufferData mIKLinesVertexBuffer{};
    VkVertexBufferData mGroundMeshVertexBuffer{};
    VkVertexBufferData mGroundMeshNeighborVertexBuffer{};
    VkVertexBufferData mInstancePathVertexBuffer{};

    /* for animated and non-animated models */
    VkShaderStorageBufferData mShaderModelRootMatrixBuffer{};
    std::vector<glm::mat4> mWorldPosMatrices{};

    // Per-instance visual data shared by static, skinned and morph draws.
    std::vector<AssimpInstanceAppearance> mInstanceAppearance{};
    VkShaderStorageBufferData mInstanceAppearanceBuffer{};

    /* for animated models */
    VkShaderStorageBufferData mShaderBoneMatrixBuffer{};
    std::vector<PerInstanceAnimData> mPerInstanceAnimData{};
    VkShaderStorageBufferData mPerInstanceAnimDataBuffer{};
    std::vector<glm::mat4> mShaderBoneMatrices{};

    std::shared_ptr<VkLineMesh> mAABBMesh = nullptr;

    /* for compute shader */
    bool mHasDedicatedComputeQueue = false;
    VkShaderStorageBufferData mShaderTRSMatrixBuffer{};

    CoordArrowsModel mCoordArrowsModel{};
    RotationArrowsModel mRotationArrowsModel{};
    ScaleArrowsModel mScaleArrowsModel{};

    VkLineMesh mCoordArrowsMesh{};
    std::shared_ptr<VkLineMesh> mLineMesh = nullptr;

    PhysXBoundaryModel mPhysXBoundaryModel;
    VkLineMesh mPhysXBoundaryMesh;
    VkVertexBufferData mPhysXBoundaryVertexBuffer{};
    VkVertexBufferData mPhysXContactTriangleVertexBuffer{};

    unsigned int mLineIndexCount = 0;

    std::weak_ptr<AssimpInstance> mControlledInstance;
    std::weak_ptr<Camera> mRuntimeFollowCamera;
    bool mMouseLock = false;
    int mMouseXPos = 0;
    int mMouseYPos = 0;
    float mMouseWheelScale = 1.0f;
    int mMouseWheelScaleShiftKey = 0;
    bool mMouseWheelScrolling = false;
    std::chrono::time_point<std::chrono::steady_clock> mMouseWheelLastScrollTime{};
    CameraSettings mSavedCameraWheelSettings{};

    bool mMousePick = false;
    int mSavedSelectedInstanceId = 0;

    bool mMouseMove = false;
    bool mMouseMoveVertical = false;
    int mMouseMoveVerticalShiftKey = 0;
    void finishEditorPoseEdit();

    void handleMovementKeys(float deltaTime);
    void updateTriangleCount();
    void updateLevelTriangleCount();
    void assignInstanceIndices();

    /* identity matrices for view and perspective, zero-initialized lighting  */
    VkUploadMatrices mMatrices{ glm::mat4(1.0f), glm::mat4(1.0f), {} };

    std::string mOrigWindowTitle;
    void setModeInWindowTitle();
    void setAppMode(appMode newMode, bool scriptsReady = false);

    void toggleFullscreen();
    void checkMouseEnable();

    bool mApplicationRunning = false;

    void undoLastOperation();
    void redoLastOperation();

    void createSettingsContainerCallbacks();
    void clearUndoRedoStacks();

    const std::string mDefaultConfigFileName = "config/conf.acfg";
    bool loadConfigFile(std::string configFileName);
    bool saveConfigFile(std::string configFileName);
    bool loadSkybox(const std::string& file);
    void clearSkybox();
    void applyAudioMix();
    void rememberSceneSettings();
    void createEmptyConfig();

    void loadDefaultFreeCam();

    bool mConfigIsDirty = false;
    std::vector<PointLight> mSavedPointLights;
    AudioMixSettings mSavedAudioMix;
    std::string mSavedSkyboxFile;
    bool mSavedDrawSkybox = false;
    std::string mWindowTitleDirtySign;
    void setConfigDirtyFlag(bool flag);
    bool getConfigDirtyFlag();

    void cloneCamera();
    void deleteCamera();
    CameraSettings mSavedCameraSettings{};

    std::string generateUniqueCameraName(std::string camBaseName);
    bool checkCameraNameUsed(std::string cameraName);

    std::vector<glm::vec3> getPositionOfAllInstances();

    void initOctree(int thresholdPerBox, int maxDepth );
    std::shared_ptr<Octree> mOctree = nullptr;
    std::shared_ptr<BoundingBox3D> mWorldBoundaries = nullptr;

    void drawAABBs(std::vector<std::shared_ptr<AssimpInstance>> instances, glm::vec4 aabbColor);
    void drawPhysXColliderPreview();
    void drawAudioPreview();
    bool initScriptDebugBuffer();
    bool initScriptDebugPipelines(const std::string& vertex, const std::string& fragment);
    void drawScriptDebug(const scripting::ScriptDebugDraw::Batch& batch);
    void drawScriptDebugLabels(const scripting::ScriptDebugDraw::Batch& batch, VkRect2D viewport);
    void cleanupScriptDebug();
    VkBuffer mScriptDebugBuffer = VK_NULL_HANDLE;
    VmaAllocation mScriptDebugAllocation = nullptr;
    VkLineVertex* mScriptDebugMapped = nullptr;
    VkPipeline mScriptDebugDepthPipeline = VK_NULL_HANDLE, mScriptDebugOverlayPipeline = VK_NULL_HANDLE;
    void appendAudioSurfacePreview(VkLineMesh& mesh);
    const AudioSurface* audioSurfaceAt(int face) const;
    struct AudioFaceRange {
      std::size_t endFace; // Exclusive end in original (pre-cooking) triangle order.
      std::weak_ptr<AssimpLevel> level;
      std::string material;
    };
    std::vector<AudioFaceRange> mAudioFaceMaterials;
    struct PlayLevelSet {
      decltype(ModelInstanceCamData::micLevels) levels;
      std::shared_ptr<const PhysXWorld::PreparedLevel> physics;
      std::shared_ptr<const navigation::GroundNavigation> navigation;
      std::shared_ptr<BoundingBox3D> bounds;
      std::shared_ptr<Octree> octree;
      std::shared_ptr<VkLineMesh> minimap;
      std::vector<AudioFaceRange> audioFaces;
      bool entry = false;
    };
    std::shared_ptr<const PlayLevelSet> mActivePlayLevels;
    decltype(ModelInstanceCamData::micLevels) mPlayEntryLevels;
    VkVertexBufferData mAudioPreviewBuffer{};
    void drawPhysXContactTriangles();
    std::shared_ptr<AssimpInstance> resolveMovementInstance() const;
    void updateControlledInstance(const std::shared_ptr<AssimpInstance>& instance);


    void updatePhysXContacts();
    void reactToInstanceCollisions();

    void resetCollisionData();

    void findInteractionInstances();
    void drawInteractionDebug();

    std::shared_ptr<GraphEditor> mGraphEditor = nullptr;
    void editGraph(std::string graphName);
    std::shared_ptr<SingleInstanceBehavior> createEmptyGraph();

    std::shared_ptr<BehaviorManager> mBehaviorManager = nullptr;
    instanceNodeActionCallback mInstanceNodeActionCallbackFunction;

    std::vector<glm::vec4> mFaceAnimPerInstanceData{};
    VkShaderStorageBufferData mFaceAnimPerInstanceDataBuffer{};

    VkShaderStorageBufferData mShaderLevelRootMatrixBuffer{};
    std::vector<glm::mat4> mLevelWorldPosMatrices{};

    void generateLevelVertexData();
    void generateLevelAABB();
    void generateLevelPhysicsAndNavigation();
    void generateLevelWireframe();

    void resetLevelData();
    void initTriangleOctree(int thresholdPerBox, int maxDepth);
    std::shared_ptr<TriangleOctree> mTriangleOctree = nullptr;

    const float GRAVITY_CONSTANT = 9.81f;

    AABB mAllLevelAABB{};
    std::shared_ptr<VkLineMesh> mLevelOctreeMesh = nullptr;
    std::shared_ptr<VkLineMesh> mLevelWireframeMesh = nullptr;

    IKSolver mIKSolver{};
    std::shared_ptr<VkLineMesh> mIKFootPointMesh = nullptr;
    std::array<std::vector<glm::vec3>, 2> mNewNodePositions{};
    std::vector<glm::mat4> mIKWorldPositionsToSolve{};
    std::vector<glm::vec3> mIKSolvedPositions{};
    std::vector<TRSMatrixData> mTRSData{};

    std::vector<glm::mat4> mIKMatrices{};
    std::vector<glm::mat4> mIKModelMatrices{};
    VkShaderStorageBufferData mIKBoneMatrixBuffer{};
    VkShaderStorageBufferData mIKTRSMatrixBuffer{};

    PathFinder mPathFinder{};
    std::shared_ptr<const navigation::GroundNavigation> mScriptNavigation;
    void generateGroundTriangleData();
    std::shared_ptr<VkLineMesh> mLevelGroundNeighborsMesh = nullptr;
    std::shared_ptr<VkLineMesh> mInstancePathMesh = nullptr;

    uint32_t mGroundMeshVertexCount = 0;

    std::vector<int> getNavTargets();
    std::random_device mRandomDevice{};
    std::default_random_engine mRandomEngine{};

    VkTextureData mSkyboxTexture{};
    std::vector<VkTextureData> mRetiredSkyboxes;
    SkyboxModel mSkyboxModel{};
    VkVertexBufferData mSkyboxBuffer{};
    uint32_t mSkyboxVertexCount = 0;

    /* Vulkan specific code */
    VkSurfaceKHR mSurface = VK_NULL_HANDLE;
    VmaAllocator rdAllocator = nullptr;

    VkDeviceSize mMinSSBOOffsetAlignment = 0;

    bool deviceInit();
    bool getQueues();
    bool initVma();
    bool createDescriptorPool();
    bool createDescriptorLayouts();
    bool createDescriptorSets();
    bool createDepthBuffer();
    bool createSelectionImage();
    bool createVertexBuffers();
    bool createMatrixUBO();
    bool createSSBOs();
    bool createSwapchain();
    bool createRenderPass();
    bool createPipelineLayouts();
    bool createPipelines();
    bool createFramebuffer();
    bool createCommandPools();
    bool createCommandBuffers();
    bool createSyncObjects();

    bool initUserInterface();

    bool recreateSwapchain();

    void updateDescriptorSets();
    void updateComputeDescriptorSets();
    void updateLevelDescriptorSets();
    void updateIKComputeDescriptorSets();

    void runComputeShaders(std::shared_ptr<AssimpModel> model, int numInstances,
      uint32_t modelOffset, uint32_t instanceOffset);

    bool runIKComputeShaders(std::shared_ptr<AssimpModel> model, int numInstances, uint32_t modelOffset);

};
