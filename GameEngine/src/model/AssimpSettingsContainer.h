#pragma once

#include <string>
#include <stack>
#include <memory>

#include <glm/glm.hpp>

#include "../vulkan/Enums.h"
#include "../vulkan/Callbacks.h"

#include "AssimpModel.h"
#include "AssimpInstance.h"
#include "../tools/Camera.h"
#include "InstanceSettings.h"
#include "../vulkan/ModelInstanceCamData.h"

struct AssimpInstanceSettings {
  std::weak_ptr<AssimpInstance> aisInstance{};
  std::shared_ptr<AssimpInstance> aisDeletedInstance{};
  InstanceSettings aisInstanceSettings{};
  InstanceSettings aisSavedInstanceSettings{};
};

struct AssimpMultiInstanceSettings {
  std::vector<AssimpInstanceSettings> amisMultiInstanceSettings{};
};

struct AssimpModelSettings {
  std::string amsModelFileName;
  int amsSelectedModel;
  int amsSavedSelectedModel;
  int amsModelPosInList;
  std::weak_ptr<AssimpModel> amsModel{};
  std::shared_ptr<AssimpModel> amsDeletedModel{};
  std::weak_ptr<AssimpInstance> amsInitialInstance{};
  std::vector<std::weak_ptr<AssimpInstance>> amsInstances{};
  std::vector<std::shared_ptr<AssimpInstance>> amsDeletedInstances{};
};

struct CameraSavedSettings {
  std::weak_ptr<Camera> ccsCamera{};
  std::shared_ptr<Camera> ccsDeletedCamera{};
  int ccsSelectedCamera;
  int ccsSavedSelectedCamera;
  CameraSettings cssCameraSettings{};
  CameraSettings cssSavedCameraSettings{};
};

struct AuthoredPoseEdit {
  std::weak_ptr<AssimpInstance> instance;
  scripting::ScriptObjectTransform before, after;
};
enum class PoseEditSource { Inspector, Viewport };

struct AuthoredInstanceEdit {
  std::weak_ptr<AssimpInstance> instance;
  InstanceSettings before, after;
};

struct UndoRedoSettings {
  undoRedoObjectType ursObjectType;
  instanceEditMode ursEditMode;
  instanceEditMode ursSavedEditMode;
  int ursSelectedInstance;
  int ursSavedSelectedInstance;
  AssimpInstanceSettings ursInstanceSettings{};
  AssimpMultiInstanceSettings ursMultiInstanceSettings{};
  AssimpModelSettings ursModelSettings{};
  CameraSavedSettings ursCameraSetings{};
  std::vector<AuthoredPoseEdit> ursPoseEdits;
  std::vector<AuthoredInstanceEdit> ursInstanceEdits;
  game_ui::Document* ursUIDocument = nullptr;
  game_ui::Document ursUIBefore, ursUIAfter;
};

class AssimpSettingsContainer {
  public:
    AssimpSettingsContainer(std::shared_ptr<AssimpInstance> nullInstance);

    int getCurrentInstance();
    instanceEditMode getCurrentEditMode();

    void applyNewInstance(std::shared_ptr<AssimpInstance> instance, int selectedInstanceId, int prevSelectedInstanceId);
    void applyDeleteInstance(std::shared_ptr<AssimpInstance> instance, int selectedInstanceId, int prevSelectedInstanceId);
    void applyNewMultiInstance(std::vector< std::shared_ptr<AssimpInstance>> instances, int selectedInstanceId, int prevSelectedInstanceId);
    void applyInstanceGroup(std::vector<AuthoredInstanceEdit> edits);
    void applyEditInstanceSettings(std::shared_ptr<AssimpInstance> instance, InstanceSettings newSettings, InstanceSettings oldSettings);

    void applyLoadModel(std::shared_ptr<AssimpModel> model, int indexPos, std::shared_ptr<AssimpInstance> firstInstance,
      int selectedModelId, int prevSelectedModelId, int selectedInstanceId, int prevSelectedInstanceId);
    void applyDeleteModel(std::shared_ptr<AssimpModel> model, int indexPos, std::vector<std::shared_ptr<AssimpInstance>> instances,
      int selectedModelId, int prevSelectedModelId, int selectedInstanceId, int prevSelectedInstanceId);

    void applySelectInstance(int selectedInstanceId, int savedSelectedInstanceId);
    void applyChangeEditMode(instanceEditMode editMode, instanceEditMode savedEditMode);

    void applyGameUI(game_ui::Document&, game_ui::Document next);
    void applyEditCameraSettings(std::shared_ptr<Camera> camera, CameraSettings newSettings, CameraSettings oldSettings);

    bool beginPoseEdit(PoseEditSource source, const std::shared_ptr<AssimpInstance>& root,
        const std::vector<std::shared_ptr<AssimpInstance>>& scene);
    bool previewPoseEdit(PoseEditSource source, const AssimpInstance& root, const scripting::ScriptObjectTransform& pose);
    bool finishPoseEdit(std::optional<PoseEditSource> source = {});
    std::shared_ptr<AssimpInstance> poseEditRoot(PoseEditSource source) const;

    void undo();
    void redo();

    getSelectedInstanceCallback getSelectedInstanceCallbackFunction;
    setSelectedInstanceCallback setSelectedInstanceCallbackFunction;
    getInstanceEditModeCallback getInstanceEditModeCallbackFunction;
    setInstanceEditModeCallback setInstanceEditModeCallbackFunction;

    instanceGetModelCallback instanceGetModelCallbackFunction;
    instanceAddCallback instanceAddCallbackFunction;
    instanceAddExistingCallback instanceAddExistingCallbackFunction;
    instanceDeleteCallback instanceDeleteCallbackFunction;

    getSelectedModelCallback getSelectedModelCallbackFunction;
    setSelectedModelCallback setSelectedModelCallbackFunction;

    modelDeleteCallback modelDeleteCallbackFunction;
    modelAddCallback modelAddCallbackFunction;
    modelAddExistingCallback modelAddExistingCallbackFunction;

    int getUndoSize();
    int getRedoSize();

    void removeStacks();

  private:
    struct ActivePoseEdit {
      PoseEditSource source;
      std::vector<AuthoredPoseEdit> poses;
      instanceEditMode editMode;
      int selection;
    };
    std::optional<ActivePoseEdit> mPoseEdit;
    std::weak_ptr<AssimpInstance> mNullInstance{};

    void removeRedoStack();

    std::stack<UndoRedoSettings> mUndoStack{};
    std::stack<UndoRedoSettings> mRedoStack{};
};
