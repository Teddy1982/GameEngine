/* Dear ImGui */
#pragma once
#include <string>
#include <optional>
#include <vector>

#include <imgui.h>

#include "../vulkan/VkRenderData.h"
#include "../model/AssimpModel.h"
#include "../model/AssimpInstance.h"
#include "../vulkan/ModelInstanceCamData.h"
#include "../model/InstanceSettings.h"
#include "ScriptComponentEdits.h"
#include "../tools/CameraSettings.h"
#include "../tools/Camera.h"
#include "../model/SingleInstanceBehavior.h"
#include "../model/AssimpLevel.h"

#include "../editor/GameObjectHierarchy.h"
#include "../editor/inspector.h"
#include "../editor/project.h"

#include "enums.h"

class InspectorWindow {
public:

    void setData(std::string filename, FileType filetype);
    void createFrame();
    void pumpScriptAttachment();
    void cancelScriptAttachment(std::uint64_t object);
    void drawScriptContextActions(const GameObject& object);

    bool init(VkRenderData& rData);

    void setModelInstanceCamData(ModelInstanceCamData& data) {
        modInstCamData = &data;
    }

    void createFrameDefault();
    void drawAudioSources();

    bool showFrameGameobjects = false;

    //void createPositionsWindow(VkRenderData& renderData, ModelInstanceCamData& modInstCamData);
    //void resetPositionWindowOctreeView();

    std::string selFilename = "";
    FileType selFileType;

    float mFramesPerSecond = 0.0f;
    /* averaging speed */
    float mAveragingAlpha = 0.96f;

    std::vector<float> mFPSValues{};
    int mNumFPSValues = 90;

    std::vector<float> mFrameTimeValues{};
    int mNumFrameTimeValues = 90;

    std::vector<float> mModelUploadValues{};
    int mNumModelUploadValues = 90;

    std::vector<float> mMatrixGenerationValues{};
    int mNumMatrixGenerationValues = 90;

    std::vector<float> mMatrixUploadValues{};
    int mNumMatrixUploadValues = 90;

    std::vector<float> mMatrixDownloadValues{};
    int mNumMatrixDownloadValues = 90;

    std::vector<float> mUiGenValues{};
    int mNumUiGenValues = 90;

    std::vector<float> mUiDrawValues{};
    int mNumUiDrawValues = 90;

    std::vector<float> mPhysXPreviewValues{};
    int mNumPhysXPreviewValues = 90;

    std::vector<float> mPhysXStepValues{};
    int mNumPhysXStepValues = 90;

    std::vector<float> mNumCollisionsValues{};
    int mNumNumCollisionValues = 90;

    std::vector<float> mBehaviorManagerValues{};
    int mNumBehaviorManagerValues = 90;

    std::vector<float> mInteractionValues{};
    int mNumInteractionValues = 90;

    std::vector<float> mFaceAnimValues{};
    int mNumFaceAnimValues = 90;


    std::vector<float> mIKValues{};
    int mNumIKValues = 90;

    std::vector<float> mLevelGroundNeighborUpdateValues{};
    int mNumLevelGroundNeighborUpdateValues = 90;

    std::vector<float> mPathFindingValues{};
    int mNumPathFindingValues = 90;

    float mNewFps = 0.0f;
    double mUpdateTime = 0.0;

    int mFpsOffset = 0;
    int mFrameTimeOffset = 0;
    int mModelUploadOffset = 0;
    int mMatrixGenOffset = 0;
    int mMatrixUploadOffset = 0;
    int mMatrixDownloadOffset = 0;
    int mUiGenOffset = 0;
    int mUiDrawOffset = 0;
    int mPhysXPreviewOffset = 0;
    int mPhysXStepOffset = 0;
    int mNumCollisionOffset = 0;
    int mBehaviorManagerOffset = 0;
    int mInteractionOffset = 0;
    int mFaceAnimOffset = 0;
    int mIkOffset = 0;
    int mLevelGroundNeighborOffset = 0;
    int mPathFindingOffset = 0;

    int mManyInstanceCreateNum = 1;
    int mManyInstanceCloneNum = 1;

    bool mPoseWidgetActive = false;
    std::shared_ptr<AssimpInstance> mCurrentInstance = nullptr;
    std::shared_ptr<AssimpModel> mCurrentModel = nullptr;

    CameraSettings mSavedCameraSettings{};
    std::shared_ptr<Camera> mCurrentCamera = nullptr;
    bool mShowDuplicateCamNameDialog = false;

    std::vector<std::string> mBoneNames{};

    std::string mNewTreeName = "Tree1";
    std::string mSelectedTreeName;
    std::string mTreeToDelete;
    std::shared_ptr<SingleInstanceBehavior> mBehaviorManager = nullptr;

    bool mModelHasFaceAnims = false;

    int mSelectedNavTarget = 0;


    static int nameInputFilter(ImGuiInputTextCallbackData* data);

    VkRenderData* renderData = nullptr;
    ModelInstanceCamData* modInstCamData = nullptr;

private:
    void drawScripting();
    void drawScriptCreatePopup(const GameObject& object, scripting::ProjectScripts& project);
    void queueScriptCreation(const GameObject& object, bool attach);
    std::optional<scripting::editor::AttachmentTarget> mPendingScript;
    std::string mScriptCreateName, mScriptActionStatus;
    std::uint64_t mScriptCreateObject = 0;
    bool mCreateAndAttach = false, mOpenScriptCreate = false;
    std::string mNewScriptVariableName;
    int mNewScriptVariableType = 0;
    std::string mScriptVariableRenameError;
    std::uint64_t mScriptVariableObjectId = 0;

    void drawAudioFileDialog();
    void drawSoundAssets();
    void drawAudioSurfaces();
    std::string mNewSoundAssetName;
    std::string mAudioFileAsset;
    std::weak_ptr<AssimpInstance> mAudioFileTarget;
    std::string mAudioFileSource;
    std::string mNewAudioSourceName;
    AudioSourceSettings mAudioSliderBefore{};

    bool InputFloatWithArrows(const char* label, float* value, float step = 0.1f)
    {
        bool changed = false;

        // Gibt jedem Feld eigene ImGui-IDs, auch für die ArrowButtons.
        ImGui::PushID(label);

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label);
        ImGui::SameLine();

        ImGui::SetNextItemWidth(120.0f);
        changed |= ImGui::InputFloat("##value", value, 0.0f, 0.0f, "%.3f");

        ImGui::SameLine(0.0f, 2.0f);
        if (ImGui::ArrowButton("##up", ImGuiDir_Up)) {
            *value += step;
            changed = true;
        }

        ImGui::SameLine(0.0f, 2.0f);
        if (ImGui::ArrowButton("##down", ImGuiDir_Down)) {
            *value -= step;
            changed = true;
        }

        ImGui::PopID();
        return changed;
    }

    bool InputIntWithArrows(const char* label, int* value, float step = 1)
    {
        bool changed = false;

        // Gibt jedem Feld eigene ImGui-IDs, auch für die ArrowButtons.
        ImGui::PushID(label);

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label);
        ImGui::SameLine();

        ImGui::SetNextItemWidth(120.0f);
        changed |= ImGui::InputInt("##value", value, 0.0f, 0.0f);

        ImGui::SameLine(0.0f, 2.0f);
        if (ImGui::ArrowButton("##up", ImGuiDir_Up)) {
            *value += step;
            changed = true;
        }

        ImGui::SameLine(0.0f, 2.0f);
        if (ImGui::ArrowButton("##down", ImGuiDir_Down)) {
            *value -= step;
            changed = true;
        }

        ImGui::PopID();
        return changed;
    }
};
