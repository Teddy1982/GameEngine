#include "GameUIEditor.h"
#include "Inspector.h"
#include <string>
#include <limits>

#include <glm/glm.hpp>
#include <glm/gtx/string_cast.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <misc/cpp/imgui_stdlib.h> // ImGui::InputText with std::string

#include <ImGuiFileDialog.h>

#include <imnodes.h>

#include <filesystem>

#include "../vulkan/CommandBuffer.h"
#include "../model/AssimpAnimClip.h"
#include "../model/AssimpSettingsContainer.h"
#include "../model/ModelSettings.h"
#include "../model/LevelSettings.h"
#include "../tools/Logger.h"
#include "../tools/AudioManager.h"
#include "../scripting/ProjectScripts.h"
#include "../octree/BoundingBox3D.h"
#include "../tools/Tools.h"

#include "imgui_internal.h"

#include "User_interface_globals.h"

void InspectorWindow::setData(std::string filename, FileType filetype) {
    selFilename = filename;
    selFileType = filetype;
}

bool InspectorWindow::init(VkRenderData& rData) {
    IMGUI_CHECKVERSION();

    ImGui::CreateContext();
    ImGuiIO& imguiIo = ImGui::GetIO();

    ImNodes::CreateContext();

    renderData = &rData;

    /* init plot vectors */
    mFPSValues.resize(mNumFPSValues);
    mFrameTimeValues.resize(mNumFrameTimeValues);
    mModelUploadValues.resize(mNumModelUploadValues);
    mMatrixGenerationValues.resize(mNumMatrixGenerationValues);
    mMatrixUploadValues.resize(mNumMatrixUploadValues);
    mMatrixDownloadValues.resize(mNumMatrixDownloadValues);
    mUiGenValues.resize(mNumUiGenValues);
    mUiDrawValues.resize(mNumUiDrawValues);
    mPhysXPreviewValues.resize(mNumPhysXPreviewValues);
    mPhysXStepValues.resize(mNumPhysXStepValues);
    mNumCollisionsValues.resize(mNumNumCollisionValues);
    mBehaviorManagerValues.resize(mNumBehaviorManagerValues);
    mInteractionValues.resize(mNumInteractionValues);
    mFaceAnimValues.resize(mNumFaceAnimValues);
    mIKValues.resize(mNumIKValues);
    mLevelGroundNeighborUpdateValues.resize(mNumLevelGroundNeighborUpdateValues);
    mPathFindingValues.resize(mNumPathFindingValues);

    /* Use CTRL to detach links */
    ImNodesIO& io = ImNodes::GetIO();
    io.LinkDetachWithModifierClick.Modifier = &ImGui::GetIO().KeyCtrl;

    return true;
}

void InspectorWindow::createFrame() {
    createFrameDefault();
    drawAudioFileDialog();
    mPoseWidgetActive = false;
    showFrameGameobjects = false;
    switch (selFileType) {
    case FileType::LEVEL:
        drawAudioSurfaces();
        break;
    case FileType::AUDIO:
        break;
    case FileType::MATERIAL:
        break;
    case FileType::MODEL:
        if (gameObjectHierarchy.selectedIndex != -1) {
            showFrameGameobjects = true;
            break;
        }
    case FileType::PREFAB:
    case FileType::SCRIPT:
        break;
    case FileType::TEXTURE:
        break;
    case FileType::UNDEFINED:
        break;
    }
    if (!mPoseWidgetActive && modInstCamData && modInstCamData->micSettingsContainer &&
        modInstCamData->micSettingsContainer->finishPoseEdit(PoseEditSource::Inspector))
        modInstCamData->micSetConfigDirtyCallbackFunction(true);
}

void InspectorWindow::createFrameDefault() {
    ImGuiIO& io = ImGui::GetIO();
    ImGuiWindowFlags imguiWindowFlags = 0;

    /* clamp manual input on all sliders to min/max */
    ImGuiSliderFlags flags = ImGuiSliderFlags_AlwaysClamp;

    /* avoid literal double compares */
    if (mUpdateTime < 0.000001) {
        mUpdateTime = ImGui::GetTime();
    }

    while (mUpdateTime < ImGui::GetTime()) {
        mFPSValues.at(mFpsOffset) = mFramesPerSecond;
        mFpsOffset = ++mFpsOffset % mNumFPSValues;

        mFrameTimeValues.at(mFrameTimeOffset) = renderData->rdFrameTime;
        mFrameTimeOffset = ++mFrameTimeOffset % mNumFrameTimeValues;

        mModelUploadValues.at(mModelUploadOffset) = renderData->rdUploadToVBOTime;
        mModelUploadOffset = ++mModelUploadOffset % mNumModelUploadValues;

        mMatrixGenerationValues.at(mMatrixGenOffset) = renderData->rdMatrixGenerateTime;
        mMatrixGenOffset = ++mMatrixGenOffset % mNumMatrixGenerationValues;

        mMatrixUploadValues.at(mMatrixUploadOffset) = renderData->rdUploadToUBOTime;
        mMatrixUploadOffset = ++mMatrixUploadOffset % mNumMatrixUploadValues;

        mMatrixDownloadValues.at(mMatrixDownloadOffset) = renderData->rdDownloadFromUBOTime;
        mMatrixDownloadOffset = ++mMatrixDownloadOffset % mNumMatrixDownloadValues;

        mUiGenValues.at(mUiGenOffset) = renderData->rdUIGenerateTime;
        mUiGenOffset = ++mUiGenOffset % mNumUiGenValues;

        mUiDrawValues.at(mUiDrawOffset) = renderData->rdUIDrawTime;
        mUiDrawOffset = ++mUiDrawOffset % mNumUiDrawValues;

        mPhysXPreviewValues.at(mPhysXPreviewOffset) = renderData->rdPhysXPreviewTime;
        mPhysXPreviewOffset = ++mPhysXPreviewOffset % mNumPhysXPreviewValues;

        mPhysXStepValues.at(mPhysXStepOffset) = renderData->rdPhysXStepTime;
        mPhysXStepOffset = ++mPhysXStepOffset % mNumPhysXStepValues;

        mNumCollisionsValues.at(mNumCollisionOffset) = renderData->rdNumberOfCollisions;
        mNumCollisionOffset = ++mNumCollisionOffset % mNumNumCollisionValues;

        mBehaviorManagerValues.at(mBehaviorManagerOffset) = renderData->rdBehaviorTime;
        mBehaviorManagerOffset = ++mBehaviorManagerOffset % mNumBehaviorManagerValues;

        mInteractionValues.at(mInteractionOffset) = renderData->rdInteractionTime;
        mInteractionOffset = ++mInteractionOffset % mNumInteractionValues;

        mFaceAnimValues.at(mFaceAnimOffset) = renderData->rdFaceAnimTime;
        mFaceAnimOffset = ++mFaceAnimOffset % mNumFaceAnimValues;


        mIKValues.at(mIkOffset) = renderData->rdIKTime;
        mIkOffset = ++mIkOffset % mNumIKValues;

        mLevelGroundNeighborUpdateValues.at(mLevelGroundNeighborOffset) = renderData->rdLevelGroundNeighborUpdateTime;
        mLevelGroundNeighborOffset = ++mLevelGroundNeighborOffset % mNumLevelGroundNeighborUpdateValues;

        mPathFindingValues.at(mPathFindingOffset) = renderData->rdPathFindingTime;
        mPathFindingOffset = ++mPathFindingOffset % mNumPathFindingValues;

        mUpdateTime += 1.0 / 30.0;
    }

    if (ImGui::Begin("Inspector", 0, imguiWindowFlags)) {
        ImGui::BeginChild("##InspectorChild");
        if (modInstCamData && game_ui::DrawInspector(*modInstCamData, renderData->rdApplicationMode == appMode::edit)) {
            ImGui::EndChild(); ImGui::End(); return;
        }
        drawScripting();

        if (ImGui::IsItemHovered()) {
            ImGui::BeginTooltip();
            float averageFPS = 0.0f;
            for (const auto value : mFPSValues) {
                averageFPS += value;
            }
            averageFPS /= static_cast<float>(mNumFPSValues);
            std::string fpsOverlay = "now:     " + std::to_string(mFramesPerSecond) + "\n30s avg: " + std::to_string(averageFPS);
            ImGui::AlignTextToFramePadding();
            ImGui::Text("FPS");
            ImGui::SameLine();
            ImGui::PlotLines("##FrameTimes", mFPSValues.data(), mFPSValues.size(), mFpsOffset, fpsOverlay.c_str(), 0.0f, std::numeric_limits<float>::max(),
                ImVec2(0, 80));
            ImGui::EndTooltip();
        }

        if (ImGui::CollapsingHeader("Info")) {
            if (renderData->rdFrameTime > 0.0) {
                mNewFps = 1.0f / renderData->rdFrameTime * 1000.f;
            }

            /* make an averge value to avoid jumps */
            mFramesPerSecond = (mAveragingAlpha * mFramesPerSecond) + (1.0f - mAveragingAlpha) * mNewFps;

            ImGui::Text("FPS: %10.4f", mFramesPerSecond);
            ImGui::Text("Triangles:              %10i", renderData->rdTriangleCount);
            ImGui::Text("Level Triangles:        %10i", renderData->rdLevelTriangleCount);

            std::string unit = "B";
            float memoryUsage = renderData->rdMatricesSize;

            if (memoryUsage > 1024.0f * 1024.0f) {
                memoryUsage /= 1024.0f * 1024.0f;
                unit = "MB";
            }
            else  if (memoryUsage > 1024.0f) {
                memoryUsage /= 1024.0f;
                unit = "KB";
            }

            ImGui::Text("Instance Matrix Size:  %8.2f %2s", memoryUsage, unit.c_str());

            ImGui::Text("PhysX Contact Pairs:       %4zu", renderData->rdNumberOfCollisions);
            ImGui::Text("PhysX Trigger Overlaps:       %zu", renderData->rdNumberOfTriggerOverlaps);
            if (ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                int averageNumCollisions = 0;
                for (const auto value : mNumCollisionsValues) {
                    averageNumCollisions += value;
                }
                averageNumCollisions /= static_cast<float>(mNumNumCollisionValues);
                std::string numCollisionsOverlay = "now:     " + std::to_string(renderData->rdNumberOfCollisions) +
                    "\n30s avg: " + std::to_string(averageNumCollisions);
                ImGui::AlignTextToFramePadding();
                ImGui::Text("Collisions");
                ImGui::SameLine();
                ImGui::PlotLines("##NumCollisions", mNumCollisionsValues.data(), mNumCollisionsValues.size(), mNumCollisionOffset,
                    numCollisionsOverlay.c_str(), 0.0f, std::numeric_limits<float>::max(), ImVec2(0, 80));
                ImGui::EndTooltip();
            }

            std::string windowDims = std::to_string(renderData->rdWidth) + "x" + std::to_string(renderData->rdHeight);
            ImGui::Text("Window Dimensions:        %10s", windowDims.c_str());

            std::string imgWindowPos = std::to_string(static_cast<int>(ImGui::GetWindowPos().x)) + "/" + std::to_string(static_cast<int>(ImGui::GetWindowPos().y));
            ImGui::Text("ImGui Window Position:  %10s", imgWindowPos.c_str());
        }

        if (ImGui::CollapsingHeader("Timers")) {
            ImGui::Text("Frame Time:              %10.4f ms", renderData->rdFrameTime);

            if (ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                float averageFrameTime = 0.0f;
                for (const auto value : mFrameTimeValues) {
                    averageFrameTime += value;
                }
                averageFrameTime /= static_cast<float>(mNumMatrixGenerationValues);
                std::string frameTimeOverlay = "now:     " + std::to_string(renderData->rdFrameTime) +
                    " ms\n30s avg: " + std::to_string(averageFrameTime) + " ms";
                ImGui::AlignTextToFramePadding();
                ImGui::Text("Frame Time       ");
                ImGui::SameLine();
                ImGui::PlotLines("##FrameTime", mFrameTimeValues.data(), mFrameTimeValues.size(), mFrameTimeOffset,
                    frameTimeOverlay.c_str(), 0.0f, std::numeric_limits<float>::max(), ImVec2(0, 80));
                ImGui::EndTooltip();
            }

            ImGui::Text("Model Upload Time:       %10.4f ms", renderData->rdUploadToVBOTime);

            if (ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                float averageModelUpload = 0.0f;
                for (const auto value : mModelUploadValues) {
                    averageModelUpload += value;
                }
                averageModelUpload /= static_cast<float>(mNumModelUploadValues);
                std::string modelUploadOverlay = "now:     " + std::to_string(renderData->rdUploadToVBOTime) +
                    " ms\n30s avg: " + std::to_string(averageModelUpload) + " ms";
                ImGui::AlignTextToFramePadding();
                ImGui::Text("VBO Upload");
                ImGui::SameLine();
                ImGui::PlotLines("##ModelUploadTimes", mModelUploadValues.data(), mModelUploadValues.size(), mModelUploadOffset,
                    modelUploadOverlay.c_str(), 0.0f, std::numeric_limits<float>::max(), ImVec2(0, 80));
                ImGui::EndTooltip();
            }

            ImGui::Text("Matrix Generation Time:  %10.4f ms", renderData->rdMatrixGenerateTime);

            if (ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                float averageMatGen = 0.0f;
                for (const auto value : mMatrixGenerationValues) {
                    averageMatGen += value;
                }
                averageMatGen /= static_cast<float>(mNumMatrixGenerationValues);
                std::string matrixGenOverlay = "now:     " + std::to_string(renderData->rdMatrixGenerateTime) +
                    " ms\n30s avg: " + std::to_string(averageMatGen) + " ms";
                ImGui::AlignTextToFramePadding();
                ImGui::Text("Matrix Generation");
                ImGui::SameLine();
                ImGui::PlotLines("##MatrixGenTimes", mMatrixGenerationValues.data(), mMatrixGenerationValues.size(), mMatrixGenOffset,
                    matrixGenOverlay.c_str(), 0.0f, std::numeric_limits<float>::max(), ImVec2(0, 80));
                ImGui::EndTooltip();
            }

            ImGui::Text("Matrix Upload Time:      %10.4f ms", renderData->rdUploadToUBOTime);

            if (ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                float averageMatrixUpload = 0.0f;
                for (const auto value : mMatrixUploadValues) {
                    averageMatrixUpload += value;
                }
                averageMatrixUpload /= static_cast<float>(mNumMatrixUploadValues);
                std::string matrixUploadOverlay = "now:     " + std::to_string(renderData->rdUploadToUBOTime) +
                    " ms\n30s avg: " + std::to_string(averageMatrixUpload) + " ms";
                ImGui::AlignTextToFramePadding();
                ImGui::Text("UBO Upload");
                ImGui::SameLine();
                ImGui::PlotLines("##MatrixUploadTimes", mMatrixUploadValues.data(), mMatrixUploadValues.size(), mMatrixUploadOffset,
                    matrixUploadOverlay.c_str(), 0.0f, std::numeric_limits<float>::max(), ImVec2(0, 80));
                ImGui::EndTooltip();
            }

            ImGui::Text("Matrix Download Time:    %10.4f ms", renderData->rdDownloadFromUBOTime);

            if (ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                float averageMatrixDownload = 0.0f;
                for (const auto value : mMatrixDownloadValues) {
                    averageMatrixDownload += value;
                }
                averageMatrixDownload /= static_cast<float>(mNumMatrixDownloadValues);
                std::string matrixDownloadOverlay = "now:     " + std::to_string(renderData->rdDownloadFromUBOTime) +
                    " ms\n30s avg: " + std::to_string(averageMatrixDownload) + " ms";
                ImGui::Text("UBO Download");
                ImGui::SameLine();
                ImGui::PlotLines("##MatrixDownloadTimes", mMatrixDownloadValues.data(), mMatrixDownloadValues.size(), mMatrixDownloadOffset,
                    matrixDownloadOverlay.c_str(), 0.0f, std::numeric_limits<float>::max(), ImVec2(0, 80));
                ImGui::EndTooltip();
            }

            ImGui::Text("UI Generation Time:      %10.4f ms", renderData->rdUIGenerateTime);

            if (ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                float averageUiGen = 0.0f;
                for (const auto value : mUiGenValues) {
                    averageUiGen += value;
                }
                averageUiGen /= static_cast<float>(mNumUiGenValues);
                std::string uiGenOverlay = "now:     " + std::to_string(renderData->rdUIGenerateTime) +
                    " ms\n30s avg: " + std::to_string(averageUiGen) + " ms";
                ImGui::AlignTextToFramePadding();
                ImGui::Text("UI Generation");
                ImGui::SameLine();
                ImGui::PlotLines("##UIGenTimes", mUiGenValues.data(), mUiGenValues.size(), mUiGenOffset,
                    uiGenOverlay.c_str(), 0.0f, std::numeric_limits<float>::max(), ImVec2(0, 80));
                ImGui::EndTooltip();
            }

            ImGui::Text("UI Draw Time:            %10.4f ms", renderData->rdUIDrawTime);

            if (ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                float averageUiDraw = 0.0f;
                for (const auto value : mUiDrawValues) {
                    averageUiDraw += value;
                }
                averageUiDraw /= static_cast<float>(mNumUiDrawValues);
                std::string uiDrawOverlay = "now:     " + std::to_string(renderData->rdUIDrawTime) +
                    " ms\n30s avg: " + std::to_string(averageUiDraw) + " ms";
                ImGui::AlignTextToFramePadding();
                ImGui::Text("UI Draw");
                ImGui::SameLine();
                ImGui::PlotLines("##UIDrawTimes", mUiDrawValues.data(), mUiDrawValues.size(), mUiDrawOffset,
                    uiDrawOverlay.c_str(), 0.0f, std::numeric_limits<float>::max(), ImVec2(0, 80));
                ImGui::EndTooltip();
            }

            ImGui::Text("PhysX Preview Draw:      %10.4f ms", renderData->rdPhysXPreviewTime);

            if (ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                float averagePhysXPreview = 0.0f;
                for (const auto value : mPhysXPreviewValues) {
                    averagePhysXPreview += value;
                }
                averagePhysXPreview /= static_cast<float>(mNumPhysXPreviewValues);
                std::string collisionDebugOverlay = "now:     " + std::to_string(renderData->rdPhysXPreviewTime) +
                    " ms\n30s avg: " + std::to_string(averagePhysXPreview) + " ms";
                ImGui::Text("PhysX Preview Draw");
                ImGui::SameLine();
                ImGui::PlotLines("##PhysXPreviewTimes", mPhysXPreviewValues.data(),
                    mPhysXPreviewValues.size(), mPhysXPreviewOffset,
                    collisionDebugOverlay.c_str(), 0.0f, std::numeric_limits<float>::max(), ImVec2(0, 80));
                ImGui::EndTooltip();
            }

            ImGui::Text("PhysX Step Time:         %10.4f ms", renderData->rdPhysXStepTime);

            if (ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                float averagePhysXStep = 0.0f;
                for (const auto value : mPhysXStepValues) {
                    averagePhysXStep += value;
                }
                averagePhysXStep /= static_cast<float>(mNumPhysXStepValues);
                std::string collisionCheckOverlay = "now:     " + std::to_string(renderData->rdPhysXStepTime) +
                    " ms\n30s avg: " + std::to_string(averagePhysXStep) + " ms";
                ImGui::Text("PhysX Step");
                ImGui::SameLine();
                ImGui::PlotLines("##PhysXStepTimes", mPhysXStepValues.data(),
                    mPhysXStepValues.size(), mPhysXStepOffset,
                    collisionCheckOverlay.c_str(), 0.0f, std::numeric_limits<float>::max(), ImVec2(0, 80));
                ImGui::EndTooltip();
            }

            ImGui::Text("Behavior Update Time:    %10.4f ms", renderData->rdBehaviorTime);

            if (ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                float averageBehavior = 0.0f;
                for (const auto value : mBehaviorManagerValues) {
                    averageBehavior += value;
                }
                averageBehavior /= static_cast<float>(mNumBehaviorManagerValues);
                std::string behaviorOverlay = "now:     " + std::to_string(renderData->rdBehaviorTime) +
                    " ms\n30s avg: " + std::to_string(averageBehavior) + " ms";
                ImGui::Text("Behavior Update");
                ImGui::SameLine();
                ImGui::PlotLines("##BehaviorUpdateTimes", mBehaviorManagerValues.data(), mBehaviorManagerValues.size(), mBehaviorManagerOffset,
                    behaviorOverlay.c_str(), 0.0f, std::numeric_limits<float>::max(), ImVec2(0, 80));
                ImGui::EndTooltip();
            }

            ImGui::Text("Interaction Update Time: %10.4f ms", renderData->rdInteractionTime);

            if (ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                float averageInteraction = 0.0f;
                for (const auto value : mInteractionValues) {
                    averageInteraction += value;
                }
                averageInteraction /= static_cast<float>(mNumInteractionValues);
                std::string interactionOverlay = "now:     " + std::to_string(renderData->rdInteractionTime) +
                    " ms\n30s avg: " + std::to_string(averageInteraction) + " ms";
                ImGui::Text("Interaction Update");
                ImGui::SameLine();
                ImGui::PlotLines("##InteractionUpdateTimes", mInteractionValues.data(), mInteractionValues.size(), mInteractionOffset,
                    interactionOverlay.c_str(), 0.0f, std::numeric_limits<float>::max(), ImVec2(0, 80));
                ImGui::EndTooltip();
            }

            ImGui::Text("Face Animation Time:     %10.4f ms", renderData->rdFaceAnimTime);

            if (ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                float averageFaceAnim = 0.0f;
                for (const auto value : mFaceAnimValues) {
                    averageFaceAnim += value;
                }
                averageFaceAnim /= static_cast<float>(mNumFaceAnimValues);
                std::string faceAnimOverlay = "now:     " + std::to_string(renderData->rdFaceAnimTime) +
                    " ms\n30s avg: " + std::to_string(averageFaceAnim) + " ms";
                ImGui::Text("Face Anim Time");
                ImGui::SameLine();
                ImGui::PlotLines("##FaceAnimTimes", mFaceAnimValues.data(), mFaceAnimValues.size(), mFaceAnimOffset,
                    faceAnimOverlay.c_str(), 0.0f, std::numeric_limits<float>::max(), ImVec2(0, 80));
                ImGui::EndTooltip();
            }

            ImGui::Text("Inverse Kinematics:      %10.4f ms", renderData->rdIKTime);

            if (ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                float averageIk = 0.0f;
                for (const auto value : mIKValues) {
                    averageIk += value;
                }
                averageIk /= static_cast<float>(mNumIKValues);
                std::string ikOverlay = "now:     " + std::to_string(renderData->rdIKTime) +
                    " ms\n30s avg: " + std::to_string(averageIk) + " ms";
                ImGui::Text("Inverse Kinematics");
                ImGui::SameLine();
                ImGui::PlotLines("##InverseKinematice", mIKValues.data(), mIKValues.size(), mIkOffset,
                    ikOverlay.c_str(), 0.0f, std::numeric_limits<float>::max(), ImVec2(0, 80));
                ImGui::EndTooltip();

            }

            ImGui::Text("Ground Neighbor Update:  %10.4f ms", renderData->rdLevelGroundNeighborUpdateTime);

            if (ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                float averageNeighborUpdate = 0.0f;
                for (const auto value : mLevelGroundNeighborUpdateValues) {
                    averageNeighborUpdate += value;
                }
                averageNeighborUpdate /= static_cast<float>(mLevelGroundNeighborUpdateValues.size());
                std::string neighborUpdateOverlay = "now:     " + std::to_string(renderData->rdLevelGroundNeighborUpdateTime) +
                    " ms\n30s avg: " + std::to_string(averageNeighborUpdate) + " ms";
                ImGui::Text("Ground Neighbor Update");
                ImGui::SameLine();
                ImGui::PlotLines("##GroundNeighborUpdate", mLevelGroundNeighborUpdateValues.data(),
                    mLevelGroundNeighborUpdateValues.size(), mLevelGroundNeighborOffset,
                    neighborUpdateOverlay.c_str(), 0.0f, std::numeric_limits<float>::max(), ImVec2(0, 80));
                ImGui::EndTooltip();
            }

            ImGui::Text("Path Finding:            %10.4f ms", renderData->rdPathFindingTime);

            if (ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                float averagePathFinding = 0.0f;
                for (const auto value : mPathFindingValues) {
                    averagePathFinding += value;
                }
                averagePathFinding /= static_cast<float>(mNumPathFindingValues);
                std::string pathFindingOverlay = "now:     " + std::to_string(renderData->rdPathFindingTime) +
                    " ms\n30s avg: " + std::to_string(averagePathFinding) + " ms";
                ImGui::Text("Path Finding");
                ImGui::SameLine();
                ImGui::PlotLines("##PathFinding", mPathFindingValues.data(), mPathFindingValues.size(), mPathFindingOffset,
                    pathFindingOverlay.c_str(), 0.0f, std::numeric_limits<float>::max(), ImVec2(0, 80));
                ImGui::EndTooltip();
            }
        }

        if (ImGui::CollapsingHeader("Music & Sound")) {
            std::vector<std::string> playlist = modInstCamData->micGetMusicPlayListCallbackFunction();
            bool audioInitialized = modInstCamData->micIsAudioManagerInitializedCallbackFunction();

            auto& mix = modInstCamData->micAudioMix;
            const bool playlistHasEntries = !playlist.empty();
            auto selected = std::find(playlist.begin(), playlist.end(), mix.selectedMusicTrack);
            int playlistPosition = selected == playlist.end() ? 0 : static_cast<int>(selected - playlist.begin());
            ImGui::BeginDisabled(!playlistHasEntries || !audioInitialized);

            bool musicPlaying = modInstCamData->micIsMusicPlayingCallbackFunction();
            bool musicPaused = modInstCamData->micIsMusicPausedCallbackFunction();

            ImGui::Text("Tracks:       ");
            ImGui::SameLine();
            if (playlistHasEntries) {
                ImGui::PushItemWidth(300.0f);
                if (ImGui::BeginCombo("##MusicCombo",
                    playlist.at(playlistPosition).c_str())) {
                    for (int i = 0; i < playlist.size(); ++i) {
                        const bool isSelected = (playlistPosition == i);
                        if (ImGui::Selectable(playlist.at(i).c_str(), isSelected)) {
                            playlistPosition = i;
                            if (mix.selectedMusicTrack != playlist.at(i)) {
                                mix.selectedMusicTrack = playlist.at(i);
                                modInstCamData->micSetConfigDirtyCallbackFunction(true);
                            }
                            modInstCamData->micPlayMusicTitleCallbackFunction(playlist.at(i));
                        }

                        if (isSelected) {
                            ImGui::SetItemDefaultFocus();
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::PopItemWidth();
            }
            else {
                ImGui::Text("No Music avialable");
            }

            if (musicPlaying) {
                ImGui::Text("Now playing: %s", modInstCamData->micGetMusicCurrentTrackCallbackFunction().c_str());
            }

            ImGui::Text("Control:      ");
            ImGui::SameLine();

            ImGui::BeginDisabled(!musicPlaying);
            ImGui::SameLine();
            if (ImGui::Button("Prev")) {
                modInstCamData->micPlayPrevMusicTrackCallbackFunction();
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(musicPlaying);
            ImGui::SameLine();
            if (ImGui::Button("Play")) {
                modInstCamData->micPlayMusicTitleCallbackFunction(playlist.at(playlistPosition));
            }

            ImGui::SameLine();
            if (ImGui::Button("Play Random")) {
                modInstCamData->micPlayRandomMusicCallbackFunction();
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(!musicPlaying);
            ImGui::SameLine();
            if (!musicPaused) {
                if (ImGui::Button("Pause")) {
                    modInstCamData->micPauseResumeMusicCallbackFunction(true);
                }
            }
            else {
                if (ImGui::Button("Resume")) {
                    modInstCamData->micPauseResumeMusicCallbackFunction(false);
                }
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(!musicPlaying);
            ImGui::SameLine();
            if (ImGui::Button("Stop")) {
                modInstCamData->micStopMusicCallbackFunction();
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(!musicPlaying);
            ImGui::SameLine();
            if (ImGui::Button("Next")) {
                modInstCamData->micPlayNextMusicTrackCallbackFunction();
            }
            ImGui::EndDisabled();

            ImGui::EndDisabled(); // Playlist controls
            const auto volumeSlider = [&](const char* label, const char* id, int& value, auto setVolume) {
                ImGui::TextUnformatted(label);
                ImGui::SameLine();
                if (ImGui::SliderInt(id, &value, 0, 128, "%d", flags | ImGuiSliderFlags_AlwaysClamp)) {
                    if (auto* audio = modInstCamData->micAudioManager) (audio->*setVolume)(value);
                    modInstCamData->micSetConfigDirtyCallbackFunction(true);
                }
            };
            volumeSlider("Music Volume:", "##MusicVolume", mix.musicVolume, &AudioManager::setMusicVolume);
            volumeSlider("Sound Volume:", "##SoundVolume", mix.soundVolume, &AudioManager::setSoundVolume);
            volumeSlider("Dialog Volume:", "##DialogVolume", mix.dialogVolume, &AudioManager::setDialogVolume);
        }

        drawSoundAssets();
        drawAudioSources();

        //================================================================
        //================================================================

        auto& instances = modInstCamData->micAssimpInstances;
        const size_t n = instances.size();

        if (n > 1) {

            //================================================================
            //=================================================================

            if (ImGui::CollapsingHeader("Camera")) {
                std::shared_ptr<Camera> cam = modInstCamData->micCameras.at(modInstCamData->micSelectedCamera);
                CameraSettings settings = cam->getCameraSettings();

                /* overwrite saved settings on camera change */
                if (mCurrentCamera != modInstCamData->micCameras.at(modInstCamData->micSelectedCamera)) {
                    mCurrentCamera = modInstCamData->micCameras.at(modInstCamData->micSelectedCamera);
                    mSavedCameraSettings = settings;
                    mBoneNames = cam->getBoneNames();
                }
                // Mask changes have their own discrete Undo records and may have been undone externally.
                mSavedCameraSettings.csPlayVisibilityMask = settings.csPlayVisibilityMask;

                /* same hack as for instances */
                int numCameras = modInstCamData->micCameras.size() - 1;
                ImGui::BeginDisabled(numCameras == 0);

                ImGui::AlignTextToFramePadding();
                ImGui::Text("Cameras:         ");
                ImGui::SameLine();

                std::string selectedCamName = "None";

                if (ImGui::ArrowButton("##CamLeft", ImGuiDir_Left) &&
                    modInstCamData->micSelectedCamera > 0) {
                    modInstCamData->micSelectedCamera--;
                }

                ImGui::SameLine();
                ImGui::PushItemWidth(180.0f);
                if (ImGui::BeginCombo("##CamCombo",
                    settings.csCamName.c_str())) {
                    for (int i = 0; i < modInstCamData->micCameras.size(); ++i) {
                        const bool isSelected = (modInstCamData->micSelectedCamera == i);
                        if (ImGui::Selectable(modInstCamData->micCameras.at(i)->getName().c_str(), isSelected)) {
                            modInstCamData->micSelectedCamera = i;
                            selectedCamName = modInstCamData->micCameras.at(modInstCamData->micSelectedCamera)->getName();
                        }

                        if (isSelected) {
                            ImGui::SetItemDefaultFocus();
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::PopItemWidth();

                ImGui::SameLine();
                if (ImGui::ArrowButton("##CamRight", ImGuiDir_Right) &&
                    modInstCamData->micSelectedCamera < modInstCamData->micCameras.size() - 1) {
                    modInstCamData->micSelectedCamera++;
                }

                ImGui::EndDisabled();

                ImGui::Text("                 ");
                ImGui::SameLine();
                if (ImGui::Button("Clone Current Camera")) {
                    modInstCamData->micCameraCloneCallbackFunction();
                    numCameras = modInstCamData->micCameras.size() - 1;
                }

                ImGui::BeginDisabled(numCameras == 0 || modInstCamData->micSelectedCamera == 0);

                ImGui::SameLine();
                if (ImGui::Button("Delete Camera")) {
                    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
                    ImGui::OpenPopup("Delete Camera?");
                }

                if (ImGui::BeginPopupModal("Delete Camera?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
                    ImGui::Text("Delete Camera '%s'?", modInstCamData->micCameras.at(modInstCamData->micSelectedCamera)->getName().c_str());

                    /* cheating a bit to get buttons more to the center */
                    ImGui::Indent();
                    ImGui::Indent();
                    ImGui::Indent();
                    if (ImGui::Button("OK") || ImGui::IsKeyPressed(ImGui::GetKeyIndex(ImGuiKey_Enter))) {
                        modInstCamData->micCameraDeleteCallbackFunction();
                        numCameras = modInstCamData->micCameras.size() - 1;
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGui::GetKeyIndex(ImGuiKey_Escape))) {
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::EndPopup();
                }

                ImGui::EndDisabled();

                /* Disallow changing default 'FreeCam' name or type */
                ImGui::BeginDisabled(modInstCamData->micSelectedCamera == 0);

                ImGuiInputTextFlags textinputFlags = ImGuiInputTextFlags_CharsNoBlank | ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackCharFilter;
                std::string camName = settings.csCamName;
                ImGui::AlignTextToFramePadding();
                ImGui::Text("Camera Name:     ");
                ImGui::SameLine();
                if (ImGui::InputText("##CamName", &camName, textinputFlags, nameInputFilter)) {
                    if (modInstCamData->micCameraNameCheckCallbackFunction(camName)) {
                        mShowDuplicateCamNameDialog = true;
                    }
                    else {
                        settings.csCamName = camName;
                        modInstCamData->micSettingsContainer->applyEditCameraSettings(
                            modInstCamData->micCameras.at(modInstCamData->micSelectedCamera),
                            settings, mSavedCameraSettings);
                        mSavedCameraSettings = settings;
                        modInstCamData->micSetConfigDirtyCallbackFunction(true);
                    }
                }

                if (mShowDuplicateCamNameDialog) {
                    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
                    ImGui::OpenPopup("Duplicate Camera Name");
                    mShowDuplicateCamNameDialog = false;
                }

                if (ImGui::BeginPopupModal("Duplicate Camera Name", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
                    ImGui::Text("Camera Name '%s' alread exists!", camName.c_str());

                    /* cheating a bit to get buttons more to the center */
                    ImGui::Indent();
                    ImGui::Indent();
                    ImGui::Indent();
                    ImGui::Indent();
                    ImGui::Indent();
                    if (ImGui::Button("OK") || ImGui::IsKeyPressed(ImGui::GetKeyIndex(ImGuiKey_Enter))) {
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::EndPopup();
                }

                ImGui::AlignTextToFramePadding();
                ImGui::Text("Camera Type:     ");
                ImGui::SameLine();
                ImGui::PushItemWidth(250.0f);

                if (ImGui::BeginCombo("##CamTypeCombo",
                    modInstCamData->micCameraTypeMap.at(settings.csCamType).c_str())) {
                    for (int i = 0; i < modInstCamData->micCameraTypeMap.size(); ++i) {
                        if (static_cast<cameraType>(i) == cameraType::thirdPerson_editMode) {
                            continue;
                        }
                        const bool isSelected = (static_cast<int>(settings.csCamType) == i);
                        if (ImGui::Selectable(modInstCamData->micCameraTypeMap[static_cast<cameraType>(i)].c_str(), isSelected)) {
                            settings.csCamType = static_cast<cameraType>(i);
                        }

                        if (isSelected) {
                            ImGui::SetItemDefaultFocus();
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::PopItemWidth();

                int followInstanceIndex = 0;
                std::string followInstanceId = "-";
                std::shared_ptr<AssimpInstance> followInstance = cam->getInstanceToFollow();
                if (followInstance) {
                    followInstanceIndex = followInstance->getInstanceIndexPosition();

                    if (followInstanceIndex >= n) {
                        followInstanceIndex = n - 1;
                    }

                    followInstanceId = std::to_string(followInstanceIndex);
                }

                if (settings.csCamType == cameraType::firstPerson || settings.csCamType == cameraType::thirdPerson || settings.csCamType == cameraType::stationaryFollowing) {
                    ImGui::AlignTextToFramePadding();
                    ImGui::Text("Following:  %4s ", followInstanceId.c_str());
                    ImGui::SameLine();
                    
                    ImGui::BeginDisabled(modInstCamData->micSelectedInstance == 0);

                    if (ImGui::Button("Use Selected Instance")) {
                        std::shared_ptr<AssimpInstance> selectedInstance = modInstCamData->micAssimpInstances.at(modInstCamData->micSelectedInstance);
                        /* this call also fills in the bone list */
                        cam->setInstanceToFollow(selectedInstance);
                        mBoneNames = cam->getBoneNames();

                        settings = cam->getCameraSettings();
                    }
                    ImGui::EndDisabled();

                    ImGui::SameLine();

                    ImGui::BeginDisabled(!followInstance);
                    if (ImGui::Button("Clear Selection")) {
                        cam->clearInstanceToFollow();
                        mBoneNames = cam->getBoneNames();

                        settings = cam->getCameraSettings();
                    }

                    ImGui::Text("                 ");
                    ImGui::SameLine();
                    if (ImGui::Button("Selected Following Instance")) {
                        modInstCamData->micSelectedInstance = followInstanceIndex;
                        std::shared_ptr<AssimpInstance> selectedInstance = modInstCamData->micAssimpInstances.at(followInstanceIndex);
                        /* this call also fills in the bone list */
                        cam->setInstanceToFollow(selectedInstance);
                        mBoneNames = cam->getBoneNames();

                        settings = cam->getCameraSettings();
                    }

                    if (settings.csCamType == cameraType::thirdPerson && followInstance) {
                        ImGui::AlignTextToFramePadding();
                        ImGui::Text("Distance:        ");
                        ImGui::SameLine();
                        ImGui::SliderFloat("##3rdPersonDistance", &settings.csThirdPersonDistance, 3.0f, 10.0f, "%.3f", flags);

                        ImGui::AlignTextToFramePadding();
                        ImGui::Text("Camera Height:   ");
                        ImGui::SameLine();
                        ImGui::SliderFloat("##3rdPersonOffset", &settings.csThirdPersonHeightOffset, 0.0f, 3.0f, "%.3f", flags);
                    }

                    if (settings.csCamType == cameraType::firstPerson && followInstance) {
                        ImGui::AlignTextToFramePadding();
                        ImGui::Text("Lock View:       ");
                        ImGui::SameLine();
                        ImGui::Checkbox("##1stPersonLockView", &settings.csFirstPersonLockView);

                        if (!cam->getBoneNames().empty()) {
                            ImGui::AlignTextToFramePadding();
                            ImGui::Text("Bone to Follow:  ");
                            ImGui::SameLine();
                            ImGui::PushItemWidth(250.0f);

                            if (ImGui::BeginCombo("##1stPersonBoneNameCombo",
                                mBoneNames.at(settings.csFirstPersonBoneToFollow).c_str())) {
                                for (int i = 0; i < mBoneNames.size(); ++i) {
                                    const bool isSelected = (settings.csFirstPersonBoneToFollow == i);
                                    if (ImGui::Selectable(mBoneNames.at(i).c_str(), isSelected)) {
                                        settings.csFirstPersonBoneToFollow = i;
                                    }

                                    if (isSelected) {
                                        ImGui::SetItemDefaultFocus();
                                    }
                                }
                                ImGui::EndCombo();
                            }
                            ImGui::PopItemWidth();
                        }

                        ImGui::AlignTextToFramePadding();
                        ImGui::Text("View Offsets:    ");
                        ImGui::SameLine();
                        ImGui::SliderFloat3("##1stPersonOffset", glm::value_ptr(settings.csFirstPersonOffsets), -1.0f, 1.0f, "%.3f", flags);
                    }

                    if (settings.csCamType == cameraType::stationaryFollowing && followInstance) {
                        ImGui::Text("Camera Height:   ");
                        ImGui::SameLine();
                        ImGui::SliderFloat("##3rdPersonOffset", &settings.csFollowCamHeightOffset, 0.0f, 5.0f, "%.3f", flags);
                    }

                    ImGui::EndDisabled();
                }

                ImGui::EndDisabled();

                /* disable settings in locked 3rd person mode */
                if (!(followInstance || settings.csCamType == cameraType::stationary)) {
                    ImGui::AlignTextToFramePadding();
                    ImGui::Text("Camera Position: ");
                    ImGui::SameLine();
                    ImGui::SliderFloat3("##CameraPos", glm::value_ptr(settings.csWorldPosition), -125.0f, 125.0f, "%.3f", flags);
                    if (ImGui::IsItemDeactivatedAfterEdit()) {
                        modInstCamData->micSettingsContainer->applyEditCameraSettings(
                            modInstCamData->micCameras.at(modInstCamData->micSelectedCamera),
                            settings, mSavedCameraSettings);
                        mSavedCameraSettings = settings;
                        modInstCamData->micSetConfigDirtyCallbackFunction(true);
                    }

                    ImGui::AlignTextToFramePadding();
                    ImGui::Text("View Azimuth:    ");
                    ImGui::SameLine();
                    ImGui::SliderFloat("##CamAzimuth", &settings.csViewAzimuth, 0.0f, 360.0f, "%.3f", flags);
                    if (ImGui::IsItemDeactivatedAfterEdit()) {
                        modInstCamData->micSettingsContainer->applyEditCameraSettings(
                            modInstCamData->micCameras.at(modInstCamData->micSelectedCamera),
                            settings, mSavedCameraSettings);
                        mSavedCameraSettings = settings;
                        modInstCamData->micSetConfigDirtyCallbackFunction(true);
                    }

                    ImGui::AlignTextToFramePadding();
                    ImGui::Text("View Elevation:  ");
                    ImGui::SameLine();
                    ImGui::SliderFloat("##CamElevation", &settings.csViewElevation, -89.0f, 89.0f, "%.3f", flags);
                    if (ImGui::IsItemDeactivatedAfterEdit()) {
                        modInstCamData->micSettingsContainer->applyEditCameraSettings(
                            modInstCamData->micCameras.at(modInstCamData->micSelectedCamera),
                            settings, mSavedCameraSettings);
                        mSavedCameraSettings = settings;
                        modInstCamData->micSetConfigDirtyCallbackFunction(true);
                    }
                } // end of locked cam type third person

                /* force projection for first and  third person cam */
                if (settings.csCamType == cameraType::firstPerson || settings.csCamType == cameraType::thirdPerson) {
                    settings.csCamProjection = cameraProjection::perspective;
                }

                /* remove perspective settings in third person mode */
                if (settings.csCamType != cameraType::firstPerson && settings.csCamType != cameraType::thirdPerson) {
                    ImGui::AlignTextToFramePadding();
                    ImGui::Text("Projection:      ");
                    ImGui::SameLine();
                    if (ImGui::RadioButton("Perspective",
                        settings.csCamProjection == cameraProjection::perspective)) {
                        settings.csCamProjection = cameraProjection::perspective;

                        modInstCamData->micSettingsContainer->applyEditCameraSettings(
                            modInstCamData->micCameras.at(modInstCamData->micSelectedCamera),
                            settings, mSavedCameraSettings);
                        mSavedCameraSettings = settings;
                        modInstCamData->micSetConfigDirtyCallbackFunction(true);
                    }
                    ImGui::SameLine();
                    if (ImGui::RadioButton("Orthogonal",
                        settings.csCamProjection == cameraProjection::orthogonal)) {
                        settings.csCamProjection = cameraProjection::orthogonal;

                        modInstCamData->micSettingsContainer->applyEditCameraSettings(
                            modInstCamData->micCameras.at(modInstCamData->micSelectedCamera),
                            settings, mSavedCameraSettings);
                        mSavedCameraSettings = settings;
                        modInstCamData->micSetConfigDirtyCallbackFunction(true);
                    }
                }

                ImGui::BeginDisabled(settings.csCamProjection == cameraProjection::orthogonal);

                ImGui::AlignTextToFramePadding();
                ImGui::Text("Field of View:   ");
                ImGui::SameLine();
                ImGui::SliderInt("##CamFOV", &settings.csFieldOfView, 40, 100, "%d", flags);
                if (ImGui::IsItemDeactivatedAfterEdit()) {
                    Logger::log(1, "%s: old FOV is %i\n", __FUNCTION__, mSavedCameraSettings.csFieldOfView);
                    Logger::log(1, "%s: new FOV is %i\n", __FUNCTION__, settings.csFieldOfView);
                    modInstCamData->micSettingsContainer->applyEditCameraSettings(
                        modInstCamData->micCameras.at(modInstCamData->micSelectedCamera),
                        settings, mSavedCameraSettings);
                    mSavedCameraSettings = settings;
                    modInstCamData->micSetConfigDirtyCallbackFunction(true);
                }

                ImGui::EndDisabled();

                /* disable orthoginal scaling in 1st and 3rd person mode, only perspective is allowed  */
                if (settings.csCamType != cameraType::firstPerson && settings.csCamType != cameraType::thirdPerson) {
                    ImGui::BeginDisabled(settings.csCamProjection == cameraProjection::perspective);

                    ImGui::AlignTextToFramePadding();
                    ImGui::Text("Ortho Scaling:   ");
                    ImGui::SameLine();
                    ImGui::SliderFloat("##CamOrthoScale", &settings.csOrthoScale, 1.0f, 50.0f, "%.3f", flags);
                    if (ImGui::IsItemDeactivatedAfterEdit()) {
                        modInstCamData->micSettingsContainer->applyEditCameraSettings(
                            modInstCamData->micCameras.at(modInstCamData->micSelectedCamera),
                            settings, mSavedCameraSettings);
                        mSavedCameraSettings = settings;
                        modInstCamData->micSetConfigDirtyCallbackFunction(true);
                    }

                    ImGui::EndDisabled();
                }

                cam->setCameraSettings(settings);
            }
        }

        if (ImGui::CollapsingHeader("Camera: Play Model Layers")) {
            // Read after the camera selector and other camera edits above; capture the actual Undo baseline.
            const auto cam = modInstCamData->micCameras.at(modInstCamData->micSelectedCamera);
            const auto before = cam->getCameraSettings();
            auto mask = before.csPlayVisibilityMask;
            const auto* project = modInstCamData->micProjectScripts;
            ImGui::Text("Camera: %s", before.csCamName.c_str());
            ImGui::TextWrapped("Only filters this camera's GameObject models in Play. Does not change the editor view or physics.");
            ImGui::BeginDisabled(renderData->rdApplicationMode != appMode::edit);
            if (ImGui::Button("All Layers")) mask = scripting::AllGameplayLayers;
            ImGui::SameLine();
            if (ImGui::Button("No Layers")) mask = 0;
            for (unsigned slot = 0; slot < scripting::MaxGameplayLayers; ++slot) {
                const auto bit = scripting::LayerBit(slot);
                bool visible = (mask & bit) != 0;
                const auto name = project ? project->Catalog().layers[slot] : std::string{};
                ImGui::PushID(static_cast<int>(slot));
                // Keep widget identity independent of user-defined layer names.
                if (ImGui::Checkbox("##visible", &visible)) mask = visible ? mask | bit : mask & ~bit;
                ImGui::SameLine();
                ImGui::Text("%u: %s", slot, name.empty() ? "(unnamed)" : name.c_str());
                ImGui::PopID();
            }
            ImGui::EndDisabled();
            if (mask != before.csPlayVisibilityMask) {
                auto after = before;
                after.csPlayVisibilityMask = mask;
                modInstCamData->micSettingsContainer->applyEditCameraSettings(cam, after, before);
                cam->setCameraSettings(after);
                if (mCurrentCamera == cam) mSavedCameraSettings.csPlayVisibilityMask = mask;
                modInstCamData->micSetConfigDirtyCallbackFunction(true);
            }
        }

        if (ImGui::CollapsingHeader("Environment")) {
            std::shared_ptr<Camera> cam = modInstCamData->micCameras.at(modInstCamData->micSelectedCamera);
            CameraSettings camSettings = cam->getCameraSettings();

            /* Skybox and fog do not work in orthographic projection, disable controls */
            ImGui::BeginDisabled(camSettings.csCamProjection == cameraProjection::orthogonal);

            ImGui::Text("Draw Skybox:    ");
            ImGui::SameLine();
            ImGui::BeginDisabled(renderData->rdSkyboxFile.empty());
            if (ImGui::Checkbox("##DrawSkybox", &renderData->rdDrawSkybox)) {
                modInstCamData->micSetConfigDirtyCallbackFunction(true);
            }
            ImGui::EndDisabled();

            ImGui::Text("Fog Density:    ");
            ImGui::SameLine();
            ImGui::SliderFloat("##LevelFogDensity", &renderData->rdFogDensity, 0.0f, 0.1f, "%.3f", flags);

            ImGui::EndDisabled();

            ImGui::Text("Light Angle E/W:");
            ImGui::SameLine();
            ImGui::SliderFloat("##LevelLightAngleEastWest", &renderData->rdLightSourceAngleEastWest, 0.0f, 180.0f, "%.2f", flags);

            ImGui::Text("Light Angle N/S:");
            ImGui::SameLine();
            ImGui::SliderFloat("##LevelLightAngleNorthSouth", &renderData->rdLightSourceAngleNorthSouth, 0.0f, 180.0f, "%.2f", flags);

            ImGui::Text("Light Intensity:");
            ImGui::SameLine();
            ImGui::SliderFloat("##LevelLightIntensity", &renderData->rdLightSourceIntensity, 0.0f, 1.0f, "%.2f", flags);

            ImGui::Text("RGB Light Color:");
            ImGui::SameLine();
            ImGui::SliderFloat3("##LevelLightCol", glm::value_ptr(renderData->rdLightSourceColor), 0.0f, 1.0f, "%.3f", flags);
        }

        if (ImGui::CollapsingHeader("Time of Day")) {
            ImGui::Text("Enable Time:   ");
            ImGui::SameLine();
            ImGui::Checkbox("##EnableToD", &renderData->rdEnableTimeOfDay);

            bool enableTimeOfDay = renderData->rdEnableTimeOfDay;
            ImGui::BeginDisabled(!enableTimeOfDay);

            int currentHour = static_cast<int>(renderData->rdTimeOfDay / 60);
            int currentMinute = static_cast<int>(renderData->rdTimeOfDay) % 60;
            ImGui::Text("Current Time:   %02i:%02i", currentHour, currentMinute);

            ImGui::Text("Scale:         ");
            ImGui::SameLine();
            ImGui::PushItemWidth(300.0f);
            ImGui::SliderFloat("##TimeScale", &renderData->rdTimeScaleFactor,
                0.1f, 50.0f, "%.4f", flags);
            ImGui::PopItemWidth();

            ImGui::EndDisabled();

            ImGui::BeginDisabled(enableTimeOfDay);

            // preset buttons
            bool presetChanged = false;
            ImGui::Text("Light Presets:  ");
            ImGui::SameLine();
            if (ImGui::Button("Default")) {
                renderData->rdTimeOfDayPreset = timeOfDay::fullLight;
                presetChanged = true;
            }
            ImGui::SameLine();
            if (ImGui::Button("Morning")) {
                renderData->rdTimeOfDayPreset = timeOfDay::morning;
                presetChanged = true;
            }
            ImGui::SameLine();
            if (ImGui::Button("Noon")) {
                renderData->rdTimeOfDayPreset = timeOfDay::noon;
                presetChanged = true;
            }
            ImGui::SameLine();
            if (ImGui::Button("Evening")) {
                renderData->rdTimeOfDayPreset = timeOfDay::evening;
                presetChanged = true;
            }
            ImGui::SameLine();
            if (ImGui::Button("Night")) {
                renderData->rdTimeOfDayPreset = timeOfDay::midnight;
                presetChanged = true;
            }

            if (presetChanged == true) {
                renderData->rdLightSourceAngleEastWest = renderData->rdTimeOfDayLightSettings[renderData->rdTimeOfDayPreset].lightAngleEW;
                renderData->rdLightSourceAngleNorthSouth = renderData->rdTimeOfDayLightSettings[renderData->rdTimeOfDayPreset].lightAngleNS;
                renderData->rdLightSourceIntensity = renderData->rdTimeOfDayLightSettings[renderData->rdTimeOfDayPreset].lightIntensity;
                renderData->rdLightSourceColor = renderData->rdTimeOfDayLightSettings[renderData->rdTimeOfDayPreset].lightColor;
            }

            ImGui::EndDisabled();
        }

        if (showFrameGameobjects == true) {
            ImGui::Text("GameObject:");
            ImGui::Separator();

            ImGui::AlignTextToFramePadding();
            ImGui::Text("Hightlight:       ");
            ImGui::SameLine();
            ImGui::Checkbox("##HighlightInstance", &renderData->rdHighlightSelectedInstance);

            if (ImGui::CollapsingHeader("Models")) {
                /* state is changed during model deletion, so save it first */
                bool modelListEmtpy = modInstCamData->micModelList.size() == 1;
                std::string selectedModelName = "None";
                std::shared_ptr<AssimpModel> selectedModel = nullptr;
                bool modelIsStatic = true;

                if (!modelListEmtpy) {
                    selectedModel = modInstCamData->micModelList.at(modInstCamData->micSelectedModel);
                    selectedModelName = selectedModel->getModelFileName().c_str();
                    modelIsStatic = !selectedModel->hasAnimations();
                }

                ImGui::BeginDisabled(modelListEmtpy);

                ImGui::AlignTextToFramePadding();
                ImGui::Text("Models:          ");
                ImGui::SameLine();
                ImGui::PushItemWidth(200.0f);
                if (ImGui::BeginCombo("##ModelCombo",
                    /* avoid access the empty model vector or the null model name */
                    selectedModelName.c_str())) {
                    for (int i = 1; i < modInstCamData->micModelList.size(); ++i) {
                        const bool isSelected = (modInstCamData->micSelectedModel == i);
                        if (ImGui::Selectable(modInstCamData->micModelList.at(i)->getModelFileName().c_str(), isSelected)) {
                            modInstCamData->micSelectedModel = i;
                            selectedModelName = modInstCamData->micModelList.at(modInstCamData->micSelectedModel)->getModelFileName();
                        }

                        if (isSelected) {
                            ImGui::SetItemDefaultFocus();
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::PopItemWidth();

                /*
                            ImGui::Text("                 ");
                            ImGui::SameLine();
                            if (ImGui::Button("Create New Instance")) {
                                std::shared_ptr<AssimpModel> currentModel = modInstCamData->micModelList[modInstCamData->micSelectedModel];
                                modInstCamData->micInstanceAddCallbackFunction(currentModel);
                                modInstCamData->micSelectedInstance = modInstCamData->micAssimpInstances.size() - 1;
                            }
                */
                ImGui::Text("Create Instances:");
                ImGui::SameLine();
                ImGui::PushItemWidth(300.0f);
                ImGui::SliderInt("##MassInstanceCreation", &mManyInstanceCreateNum, 1, 100, "%d", flags);
                ImGui::PopItemWidth();
                ImGui::Text("");
                ImGui::SameLine(0.0f, 130.0f);
                if (ImGui::Button("Create Instance(s)##Create")) {
                    std::shared_ptr<AssimpModel> currentModel = modInstCamData->micModelList[modInstCamData->micSelectedModel];
                    if (gameObjectHierarchy.selectedIndex != -1) {
                        gameObjectHierarchy.cloneGameObject(gameObjectHierarchy.gameObjects[gameObjectHierarchy.selectedIndex].id, mManyInstanceCreateNum);
                    }
                }

                ImGui::SameLine();
                if (ImGui::Button("Delete Model")) {
                    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
                    ImGui::OpenPopup("Delete Model?");
                }

                if (ImGui::BeginPopupModal("Delete Model?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
                    ImGui::Text("Delete Model '%s'?", modInstCamData->micModelList.at(modInstCamData->micSelectedModel)->getModelFileName().c_str());

                    /* cheating a bit to get buttons more to the center */
                    ImGui::Indent();
                    ImGui::Indent();
                    if (ImGui::Button("OK") || ImGui::IsKeyPressed(ImGui::GetKeyIndex(ImGuiKey_Enter))) {
                        modInstCamData->micModelDeleteCallbackFunction(modInstCamData->micModelList.at(modInstCamData->micSelectedModel)->getModelFileName(), true);

                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGui::GetKeyIndex(ImGuiKey_Escape))) {
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::EndPopup();
                }

                ImGui::EndDisabled();

                ImGui::BeginDisabled(modelIsStatic);

                size_t numTrees = modInstCamData->micBehaviorData.size();

                ImGui::BeginDisabled(numTrees == 0);
                if (numTrees == 0) {
                    mSelectedTreeName = "None";
                    mBehaviorManager.reset();
                }
                else {
                    if (mSelectedTreeName.empty() || mSelectedTreeName == "None") {
                        mSelectedTreeName = modInstCamData->micBehaviorData.begin()->first;
                    }
                    if (!mBehaviorManager) {
                        mBehaviorManager = modInstCamData->micBehaviorData.begin()->second;
                    }
                }

                ImGui::AlignTextToFramePadding();
                ImGui::Text("Change Template: ");
                ImGui::SameLine();
                ImGui::PushItemWidth(200.0f);
                if (ImGui::BeginCombo("##ModelTreeTemplateCombo", mSelectedTreeName.c_str())) {
                    for (const auto& tree : modInstCamData->micBehaviorData) {
                        const bool isSelected = (tree.first == mSelectedTreeName);
                        if (ImGui::Selectable(tree.first.c_str(), isSelected)) {
                            mSelectedTreeName = tree.first;
                            mBehaviorManager = tree.second;
                        }

                        if (isSelected) {
                            ImGui::SetItemDefaultFocus();
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::PopItemWidth();
                ImGui::SameLine();
                if (ImGui::Button("Set Template##Model")) {
                    modInstCamData->micModelAddBehaviorCallbackFunction(selectedModelName, mBehaviorManager);
                }
                ImGui::SameLine();

                ImGui::EndDisabled();

                if (ImGui::Button("Clear Template##Model")) {
                    modInstCamData->micModelDelBehaviorCallbackFunction(selectedModelName);
                }

                ImGui::EndDisabled();

                bool isNavTarget = false;

                const auto& models = modInstCamData->micModelList;
                const bool modelListEmpty = models.empty();

                int selected = modInstCamData->micSelectedModel;
                if (!modelListEmpty) {
                    if (selected < 0 || static_cast<size_t>(selected) >= models.size()) {
                        selected = 0;
                        modInstCamData->micSelectedModel = 0;
                    }
                }

                ImGui::BeginDisabled(modelListEmtpy);
                if (!modelListEmpty) {
                    std::shared_ptr<AssimpModel> currentModel = models[selected];
                    isNavTarget = currentModel->isNavigationTarget();
                }

                ImGui::AlignTextToFramePadding();
                ImGui::Text("Use as NavTarget:");
                ImGui::SameLine();
                ImGui::Checkbox("##ModelIsNavTarget", &isNavTarget);
                ImGui::EndDisabled();
                if (!modelListEmpty) {
                    std::shared_ptr<AssimpModel> currentModel = modInstCamData->micModelList[modInstCamData->micSelectedModel];
                    currentModel->setAsNavigationTarget(isNavTarget);
                }
            }

            if (ImGui::CollapsingHeader("Model Idle/Walk/Run Blendings")) {
                /* close the other animation header */
                ImGui::GetStateStorage()->SetInt(ImGui::GetID("Model Animation Mappings"), 0);
                ImGui::GetStateStorage()->SetInt(ImGui::GetID("Model Allowed Clip Orders"), 0);

                size_t numberOfInstances = modInstCamData->micAssimpInstances.size() - 1;

                InstanceSettings settings;
                ModelSettings modSettings;
                size_t numberOfClips = 0;

                static int clipOne = 0;
                static int clipTwo = 0;
                static int clipThree = 0;

                static float clipOneSpeed = 1.0f;
                static float clipTwoSpeed = 1.0f;
                static float clipThreeSpeed = 1.0f;

                static moveDirection direction = moveDirection::any;

                static float blendFactor = 0.0f;

                //if (numberOfInstances > 0 && modInstCamData->micSelectedInstance > 0) {
                if (numberOfInstances > 0 && gameObjectHierarchy.selectedIndex != -1) {
                    mCurrentInstance = gameObjectHierarchy.gameObjects.at(gameObjectHierarchy.selectedIndex).instance;
                    mCurrentModel = mCurrentInstance->getModel();
                    settings = mCurrentInstance->getInstanceSettings();

                    numberOfClips = mCurrentModel->getAnimClips().size();
                    modSettings = mCurrentModel->getModelSettings();

                    if (mCurrentInstance != modInstCamData->micAssimpInstances.at(modInstCamData->micSelectedInstance)) {
                        mCurrentInstance = modInstCamData->micAssimpInstances.at(modInstCamData->micSelectedInstance);
                        mCurrentModel = mCurrentInstance->getModel();
                        settings = mCurrentInstance->getInstanceSettings();

                        numberOfClips = mCurrentModel->getAnimClips().size();
                        modSettings = mCurrentModel->getModelSettings();

                        if (!modSettings.msIWRBlendings.empty()) {
                            direction = modSettings.msIWRBlendings.begin()->first;
                            IdleWalkRunBlending blend = modSettings.msIWRBlendings.begin()->second;
                            clipOne = blend.iwrbIdleClipNr;
                            clipOneSpeed = blend.iwrbIdleClipSpeed;
                            clipTwo = blend.iwrbWalkClipNr;
                            clipTwoSpeed = blend.iwrbWalkClipSpeed;
                            clipThree = blend.iwrbRunClipNr;
                            clipThreeSpeed = blend.iwrbRunClipSpeed;
                        }
                        else {
                            clipOne = 0;
                            clipTwo = 0;
                            clipThree = 0;

                            clipOneSpeed = 1.0f;
                            clipTwoSpeed = 1.0f;
                            clipThreeSpeed = 1.0f;

                            direction = moveDirection::any;
                        }

                        blendFactor = 0.0f;
                        mCurrentModel->setModelSettings(modSettings);
                    }
                }

                if (numberOfInstances > 0 && numberOfClips > 0) {
                    std::vector<std::shared_ptr<AssimpAnimClip>> animClips =
                        mCurrentInstance->getModel()->getAnimClips();

                    ImGui::AlignTextToFramePadding();
                    ImGui::Text("Dir: ");
                    ImGui::SameLine();
                    ImGui::PushItemWidth(100.0f);
                    if (ImGui::BeginCombo("##DirCombo",
                        modInstCamData->micMoveDirectionMap.at(direction).c_str())) {
                        for (int i = 0; i < modInstCamData->micMoveDirectionMap.size(); ++i) {
                            if (modInstCamData->micMoveDirectionMap[static_cast<moveDirection>(i)].empty()) {
                                continue;
                            }
                            const bool isSelected = (static_cast<int>(direction) == i);
                            if (ImGui::Selectable(modInstCamData->micMoveDirectionMap[static_cast<moveDirection>(i)].c_str(), isSelected)) {
                                direction = static_cast<moveDirection>(i);
                            }

                            if (isSelected) {
                                ImGui::SetItemDefaultFocus();
                            }
                        }
                        ImGui::EndCombo();
                    }
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                        ImGui::SetTooltip("Movement direction to configure");
                    }
                    ImGui::PopItemWidth();

                    ImGui::AlignTextToFramePadding();
                    ImGui::Text("Idle:");
                    ImGui::SameLine();
                    ImGui::PushItemWidth(100.0f);
                    if (ImGui::BeginCombo("##FirstClipCombo",
                        animClips.at(clipOne)->getClipName().c_str())) {
                        for (int i = 0; i < animClips.size(); ++i) {
                            const bool isSelected = (clipOne == i);
                            if (ImGui::Selectable(animClips.at(i)->getClipName().c_str(), isSelected)) {
                                clipOne = i;
                            }

                            if (isSelected) {
                                ImGui::SetItemDefaultFocus();
                            }
                        }
                        ImGui::EndCombo();
                    }
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                        ImGui::SetTooltip("Clip name of selected 'Idle' animation clip");
                    }
                    ImGui::PopItemWidth();

                    ImGui::SameLine();
                    ImGui::PushItemWidth(200.0f);
                    ImGui::SliderFloat("##ClipOneSpeed", &clipOneSpeed, 0.0f, 15.0f, "%.4f", flags);
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                        ImGui::SetTooltip("Replay speed of selected 'Idle' animation clip");
                    }
                    ImGui::PopItemWidth();

                    ImGui::AlignTextToFramePadding();
                    ImGui::Text("Walk:");
                    ImGui::SameLine();
                    ImGui::PushItemWidth(100.0f);
                    if (ImGui::BeginCombo("##SecondClipCombo",
                        animClips.at(clipTwo)->getClipName().c_str())) {
                        for (int i = 0; i < animClips.size(); ++i) {
                            const bool isSelected = (clipTwo == i);
                            if (ImGui::Selectable(animClips.at(i)->getClipName().c_str(), isSelected)) {
                                clipTwo = i;
                            }

                            if (isSelected) {
                                ImGui::SetItemDefaultFocus();
                            }
                        }
                        ImGui::EndCombo();
                    }
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                        ImGui::SetTooltip("Clip name of selected 'Walk' animation clip");
                    }
                    ImGui::PopItemWidth();

                    ImGui::SameLine();
                    ImGui::PushItemWidth(200.0f);
                    ImGui::SliderFloat("##ClipTwoSpeed", &clipTwoSpeed, 0.0f, 15.0f, "%.4f", flags);
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                        ImGui::SetTooltip("Replay speed of selected 'Walk' animation clip");
                    }
                    ImGui::PopItemWidth();

                    ImGui::AlignTextToFramePadding();
                    ImGui::Text("Run: ");
                    ImGui::SameLine();
                    ImGui::PushItemWidth(100.0f);
                    if (ImGui::BeginCombo("##ThirdClipCombo",
                        animClips.at(clipThree)->getClipName().c_str())) {
                        for (int i = 0; i < animClips.size(); ++i) {
                            const bool isSelected = (clipThree == i);
                            if (ImGui::Selectable(animClips.at(i)->getClipName().c_str(), isSelected)) {
                                clipThree = i;
                            }

                            if (isSelected) {
                                ImGui::SetItemDefaultFocus();
                            }
                        }
                        ImGui::EndCombo();
                    }
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                        ImGui::SetTooltip("Clip name of selected 'Run' animation clip");
                    }
                    ImGui::PopItemWidth();

                    ImGui::SameLine();
                    ImGui::PushItemWidth(200.0f);
                    ImGui::SliderFloat("##ClipThreeSpeed", &clipThreeSpeed, 0.0f, 15.0f, "%.4f", flags);
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                        ImGui::SetTooltip("Replay speed of selected 'Run' animation clip");
                    }
                    ImGui::PopItemWidth();

                    ImGui::SameLine();
                    if (ImGui::Button("Save##Blending")) {
                        IdleWalkRunBlending blend;
                        blend.iwrbIdleClipNr = clipOne;
                        blend.iwrbIdleClipSpeed = clipOneSpeed;
                        blend.iwrbWalkClipNr = clipTwo;
                        blend.iwrbWalkClipSpeed = clipTwoSpeed;
                        blend.iwrbRunClipNr = clipThree;
                        blend.iwrbRunClipSpeed = clipThreeSpeed;

                        modSettings.msIWRBlendings[direction] = blend;
                    }
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                        ImGui::SetTooltip("Save or update the current settings");
                    }

                    unsigned int buttonId = 0;
                    for (auto iter = modSettings.msIWRBlendings.begin(); iter != modSettings.msIWRBlendings.end(); /* done while erasing */) {
                        moveDirection dir = (*iter).first;
                        IdleWalkRunBlending blend = (*iter).second;
                        ImGui::AlignTextToFramePadding();
                        ImGui::Text("%8s: %s(%2.2f)/%s(%2.2f)/%s(%2.2f)", modInstCamData->micMoveDirectionMap[dir].c_str(),
                            animClips.at(blend.iwrbIdleClipNr)->getClipName().c_str(),
                            blend.iwrbIdleClipSpeed,
                            animClips.at(blend.iwrbWalkClipNr)->getClipName().c_str(),
                            blend.iwrbWalkClipSpeed,
                            animClips.at(blend.iwrbRunClipNr)->getClipName().c_str(),
                            blend.iwrbRunClipSpeed
                        );

                        ImGui::SameLine();
                        ImGui::PushID(buttonId++);
                        if (ImGui::Button("Edit##Blending")) {
                            direction = dir;
                            clipOne = blend.iwrbIdleClipNr;
                            clipOneSpeed = blend.iwrbIdleClipSpeed;
                            clipTwo = blend.iwrbWalkClipNr;
                            clipTwoSpeed = blend.iwrbWalkClipSpeed;
                            clipThree = blend.iwrbRunClipNr;
                            clipThreeSpeed = blend.iwrbRunClipSpeed;
                        }
                        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                            ImGui::SetTooltip("Load the settings of this blending");
                        }
                        ImGui::PopID();
                        ImGui::SameLine();
                        ImGui::PushID(buttonId++);
                        if (ImGui::Button("Remove##Blending")) {
                            iter = modSettings.msIWRBlendings.erase(iter);
                        }
                        else {
                            ++iter;
                        }
                        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                            ImGui::SetTooltip("Remove this blending");
                        }
                        ImGui::PopID();
                    }

                    ImGui::AlignTextToFramePadding();
                    ImGui::Text("Enable Preview:");
                    ImGui::SameLine();
                    ImGui::Checkbox("##BlendPreviewTestMode", &modSettings.msPreviewMode);

                    ImGui::BeginDisabled(!modSettings.msPreviewMode);

                    ImGui::AlignTextToFramePadding();
                    ImGui::Text("      %-12s %14s %22s", animClips.at(clipOne)->getClipName().c_str(), animClips.at(clipTwo)->getClipName().c_str(), animClips.at(clipThree)->getClipName().c_str());
                    ImGui::Text("Test:");
                    ImGui::SameLine();
                    ImGui::PushItemWidth(350.0f);
                    ImGui::SliderFloat("##ClipBlending", &blendFactor, 0.0f, 2.0f, "", flags);
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                        ImGui::SetTooltip("Select blending level between the three animation clips");
                    }
                    ImGui::PopItemWidth();

                    if (blendFactor <= 1.0f) {
                        settings.isFirstAnimClipNr = clipOne;
                        settings.isSecondAnimClipNr = clipTwo;
                        settings.isAnimBlendFactor = blendFactor;
                        settings.isAnimSpeedFactor = glm::mix(clipOneSpeed, clipTwoSpeed, settings.isAnimBlendFactor);
                    }
                    else {
                        settings.isFirstAnimClipNr = clipTwo;
                        settings.isSecondAnimClipNr = clipThree;
                        settings.isAnimBlendFactor = blendFactor - 1.0f;
                        settings.isAnimSpeedFactor = glm::mix(clipTwoSpeed, clipThreeSpeed, settings.isAnimBlendFactor);
                    }

                    ImGui::EndDisabled();

                    mCurrentInstance->setInstanceSettings(settings);
                    mCurrentModel->setModelSettings(modSettings);
                }
            }

            if (ImGui::CollapsingHeader("Model Animation Mappings")) {
                /* close the other animation header */
                ImGui::GetStateStorage()->SetInt(ImGui::GetID("Model Idle/Walk/Run Blendings"), 0);
                ImGui::GetStateStorage()->SetInt(ImGui::GetID("Model Allowed Clip Orders"), 0);

                size_t numberOfInstances = modInstCamData->micAssimpInstances.size() - 1;

                InstanceSettings settings;
                ModelSettings modSettings;
                size_t numberOfClips = 0;

                static moveState state = static_cast<moveState>(0);
                static int clipNr = 0;
                static float clipSpeed = 1.0f;

                if (numberOfInstances > 0 && gameObjectHierarchy.selectedIndex != -1) {
                    mCurrentInstance = gameObjectHierarchy.gameObjects.at(gameObjectHierarchy.selectedIndex).instance;
                    mCurrentModel = mCurrentInstance->getModel();
                    settings = mCurrentInstance->getInstanceSettings();

                    numberOfClips = mCurrentModel->getAnimClips().size();
                    modSettings = mCurrentModel->getModelSettings();

                    ImGui::AlignTextToFramePadding();
                    ImGui::Text("Enable Preview:");
                    ImGui::SameLine();
                    ImGui::Checkbox("##MapPreviewTestMode", &modSettings.msPreviewMode);

                    if (mCurrentInstance != modInstCamData->micAssimpInstances.at(modInstCamData->micSelectedInstance)) {
                        mCurrentInstance = modInstCamData->micAssimpInstances.at(modInstCamData->micSelectedInstance);
                        mCurrentModel = mCurrentInstance->getModel();
                        settings = mCurrentInstance->getInstanceSettings();

                        numberOfClips = mCurrentModel->getAnimClips().size();
                        modSettings = mCurrentModel->getModelSettings();

                        if (!modSettings.msActionClipMappings.empty()) {
                            state = modSettings.msActionClipMappings.begin()->first;
                            ActionAnimation savedAnim = modSettings.msActionClipMappings.begin()->second;
                            clipNr = savedAnim.aaClipNr;
                            clipSpeed = savedAnim.aaClipSpeed;
                        }
                        else {
                            state = static_cast<moveState>(0);
                            clipNr = 0;
                            clipSpeed = 1.0f;
                        }

                        mCurrentModel->setModelSettings(modSettings);
                    }
                }

                if (numberOfInstances > 0 && numberOfClips > 0) {
                    std::vector<std::shared_ptr<AssimpAnimClip>> animClips =
                        mCurrentInstance->getModel()->getAnimClips();

                    ImGui::Text("State           Clip           Speed");
                    ImGui::PushItemWidth(100.0f);
                    if (ImGui::BeginCombo("##MapCombo",
                        modInstCamData->micMoveStateMap.at(state).c_str())) {
                        /* skip idle/walk/run */
                        for (int i = 3; i < static_cast<int>(moveState::NUM); ++i) {
                            const bool isSelected = (static_cast<int>(state) == i);
                            if (ImGui::Selectable(modInstCamData->micMoveStateMap[static_cast<moveState>(i)].c_str(), isSelected)) {
                                state = static_cast<moveState>(i);
                            }

                            if (isSelected) {
                                ImGui::SetItemDefaultFocus();
                            }
                        }
                        ImGui::EndCombo();
                    }
                    ImGui::PopItemWidth();

                    ImGui::SameLine();
                    ImGui::PushItemWidth(100.0f);
                    if (ImGui::BeginCombo("##ActionClipCombo",
                        animClips.at(clipNr)->getClipName().c_str())) {
                        for (int i = 0; i < animClips.size(); ++i) {
                            const bool isSelected = (clipNr == i);
                            if (ImGui::Selectable(animClips.at(i)->getClipName().c_str(), isSelected)) {
                                clipNr = i;
                            }

                            if (isSelected) {
                                ImGui::SetItemDefaultFocus();
                            }
                        }
                        ImGui::EndCombo();
                    }
                    ImGui::PopItemWidth();

                    ImGui::SameLine();
                    ImGui::PushItemWidth(200.0f);
                    ImGui::SliderFloat("##ActionClipSpeed", &clipSpeed, 0.0f, 15.0f, "%.4f", flags);
                    ImGui::PopItemWidth();

                    ImGui::SameLine();
                    if (ImGui::Button("Save##Action")) {
                        ActionAnimation anim;
                        anim.aaClipNr = clipNr;
                        anim.aaClipSpeed = clipSpeed;

                        modSettings.msActionClipMappings[state] = anim;
                    }
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                        ImGui::SetTooltip("Save or update the current acion mapping");
                    }

                    unsigned int buttonId = 0;
                    for (auto iter = modSettings.msActionClipMappings.begin(); iter != modSettings.msActionClipMappings.end(); /* done while erasing */) {
                        moveState savedState = (*iter).first;
                        ActionAnimation anim = (*iter).second;
                        ImGui::AlignTextToFramePadding();
                        ImGui::Text("%8s: %s(%2.2f)", modInstCamData->micMoveStateMap[savedState].c_str(),
                            animClips.at(anim.aaClipNr)->getClipName().c_str(),
                            anim.aaClipSpeed
                        );

                        ImGui::SameLine();
                        ImGui::PushID(buttonId++);
                        if (ImGui::Button("Edit##Action")) {
                            state = savedState;
                            clipNr = anim.aaClipNr;
                            clipSpeed = anim.aaClipSpeed;
                        }
                        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                            ImGui::SetTooltip("Load the settings of this action mapping");
                        }
                        ImGui::PopID();
                        ImGui::SameLine();
                        ImGui::PushID(buttonId++);
                        if (ImGui::Button("Remove##Action")) {
                            iter = modSettings.msActionClipMappings.erase(iter);
                        }
                        else {
                            ++iter;
                        }
                        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                            ImGui::SetTooltip("Remove this action mapping");
                        }
                        ImGui::PopID();
                    }

                    settings.isFirstAnimClipNr = clipNr;
                    settings.isSecondAnimClipNr = clipNr;
                    settings.isAnimSpeedFactor = clipSpeed;
                    settings.isAnimBlendFactor = 0.0f;

                    mCurrentInstance->setInstanceSettings(settings);
                    mCurrentModel->setModelSettings(modSettings);
                }
            }

            if (ImGui::CollapsingHeader("Model Allowed Clip Orders")) {
                /* close the other animation header */
                ImGui::GetStateStorage()->SetInt(ImGui::GetID("Model Idle/Walk/Run Blendings"), 0);
                ImGui::GetStateStorage()->SetInt(ImGui::GetID("Model Animation Mappings"), 0);

                size_t numberOfInstances = modInstCamData->micAssimpInstances.size() - 1;

                ModelSettings modSettings;
                size_t numberOfClips = 0;

                static moveState stateOne = moveState::idle;
                static moveState stateTwo = moveState::idle;

                if (numberOfInstances > 0 && gameObjectHierarchy.selectedIndex != -1) {
                    mCurrentInstance = gameObjectHierarchy.gameObjects.at(gameObjectHierarchy.selectedIndex).instance;
                    mCurrentModel = mCurrentInstance->getModel();

                    numberOfClips = mCurrentModel->getAnimClips().size();
                    modSettings = mCurrentModel->getModelSettings();

                    if (mCurrentInstance != modInstCamData->micAssimpInstances.at(modInstCamData->micSelectedInstance)) {
                        mCurrentInstance = modInstCamData->micAssimpInstances.at(modInstCamData->micSelectedInstance);
                        mCurrentModel = mCurrentInstance->getModel();

                        numberOfClips = mCurrentModel->getAnimClips().size();
                        modSettings = mCurrentModel->getModelSettings();
                    }
                }

                if (numberOfInstances > 0 && numberOfClips > 0) {
                    std::vector<std::shared_ptr<AssimpAnimClip>> animClips =
                        mCurrentInstance->getModel()->getAnimClips();

                    ImGui::Text("Source          Destination");

                    ImGui::PushItemWidth(100.0f);
                    if (ImGui::BeginCombo("##SourceStateCombo",
                        modInstCamData->micMoveStateMap.at(stateOne).c_str())) {
                        for (int i = 0; i < static_cast<int>(moveState::NUM); ++i) {
                            const bool isSelected = (static_cast<int>(stateOne) == i);
                            if (ImGui::Selectable(modInstCamData->micMoveStateMap[static_cast<moveState>(i)].c_str(), isSelected)) {
                                stateOne = static_cast<moveState>(i);
                            }

                            if (isSelected) {
                                ImGui::SetItemDefaultFocus();
                            }
                        }
                        ImGui::EndCombo();
                    }
                    ImGui::PopItemWidth();

                    ImGui::SameLine();
                    ImGui::PushItemWidth(100.0f);
                    if (ImGui::BeginCombo("##DestStateCombo",
                        modInstCamData->micMoveStateMap.at(stateTwo).c_str())) {
                        for (int i = 0; i < static_cast<int>(moveState::NUM); ++i) {
                            const bool isSelected = (static_cast<int>(stateTwo) == i);
                            if (ImGui::Selectable(modInstCamData->micMoveStateMap[static_cast<moveState>(i)].c_str(), isSelected)) {
                                stateTwo = static_cast<moveState>(i);
                            }

                            if (isSelected) {
                                ImGui::SetItemDefaultFocus();
                            }
                        }
                        ImGui::EndCombo();
                    }
                    ImGui::PopItemWidth();

                    ImGui::SameLine();
                    if (ImGui::Button("Save##Order")) {
                        std::pair<moveState, moveState> order = std::make_pair(stateOne, stateTwo);
                        modSettings.msAllowedStateOrder.insert(order);
                    }
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                        ImGui::SetTooltip("Save or update the current clip order");
                    }

                    unsigned int buttonId = 0;
                    for (auto iter = modSettings.msAllowedStateOrder.begin(); iter != modSettings.msAllowedStateOrder.end(); /* done while erasing */) {
                        std::pair<moveState, moveState> order = *iter;

                        ImGui::AlignTextToFramePadding();
                        ImGui::Text("From: %s to %s (and back)", modInstCamData->micMoveStateMap.at(order.first).c_str(), modInstCamData->micMoveStateMap.at(order.second).c_str());

                        ImGui::SameLine();
                        ImGui::PushID(buttonId++);
                        if (ImGui::Button("Edit##Order")) {
                            stateOne = order.first;
                            stateTwo = order.second;
                        }
                        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                            ImGui::SetTooltip("Load this clip order");
                        }
                        ImGui::PopID();
                        ImGui::SameLine();
                        ImGui::PushID(buttonId++);
                        if (ImGui::Button("Remove##Order")) {
                            iter = modSettings.msAllowedStateOrder.erase(iter);
                        }
                        else {
                            ++iter;
                        }
                        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                            ImGui::SetTooltip("Remove this clip order");
                        }
                        ImGui::PopID();
                    }

                    mCurrentModel->setModelSettings(modSettings);
                }
            }

            if (ImGui::CollapsingHeader("Model Head Movement Animation Mappings")) {
                size_t numberOfInstances = modInstCamData->micAssimpInstances.size() - 1;

                InstanceSettings settings;
                ModelSettings modSettings;
                static int clipNr = 0;

                if (numberOfInstances > 0 && gameObjectHierarchy.selectedIndex != -1) {
                    mCurrentInstance = gameObjectHierarchy.gameObjects.at(gameObjectHierarchy.selectedIndex).instance;
                    mCurrentModel = mCurrentInstance->getModel();
                    settings = mCurrentInstance->getInstanceSettings();
                    modSettings = mCurrentModel->getModelSettings();

                    clipNr = 0;

                    if (mCurrentInstance != modInstCamData->micAssimpInstances.at(modInstCamData->micSelectedInstance)) {
                        mCurrentInstance = modInstCamData->micAssimpInstances.at(modInstCamData->micSelectedInstance);
                        mCurrentModel = mCurrentInstance->getModel();
                        settings = mCurrentInstance->getInstanceSettings();
                        modSettings = mCurrentModel->getModelSettings();
                    }

                    if (mCurrentModel->hasAnimations()) {
                        std::vector<std::shared_ptr<AssimpAnimClip>> animClips =
                            mCurrentInstance->getModel()->getAnimClips();

                        /* init mapping with default values if empty */
                        if (modSettings.msHeadMoveClipMappings.empty()) {
                            for (int i = 0; i < static_cast<int>(headMoveDirection::NUM); ++i) {
                                modSettings.msHeadMoveClipMappings[static_cast<headMoveDirection>(i)] = -1;
                            }
                        }

                        ImGui::AlignTextToFramePadding();
                        ImGui::Text("       Clip:");
                        ImGui::SameLine();
                        ImGui::PushItemWidth(160.0f);
                        if (ImGui::BeginCombo("##HeadMoveClipCombo",
                            animClips.at(clipNr)->getClipName().c_str())) {
                            for (int i = 0; i < animClips.size(); ++i) {
                                const bool isSelected = (clipNr == i);
                                if (ImGui::Selectable(animClips.at(i)->getClipName().c_str(), isSelected)) {
                                    clipNr = i;
                                }

                                if (isSelected) {
                                    ImGui::SetItemDefaultFocus();
                                }
                            }
                            ImGui::EndCombo();
                        }
                        ImGui::PopItemWidth();

                        unsigned int buttonId = 0;
                        for (int i = 0; i < static_cast<int>(headMoveDirection::NUM); ++i) {
                            headMoveDirection headMoveDir = static_cast<headMoveDirection>(i);
                            ImGui::Text("%10s:", modInstCamData->micHeadMoveAnimationNameMap[headMoveDir].c_str());
                            ImGui::AlignTextToFramePadding();

                            ImGui::SameLine();
                            if (modSettings.msHeadMoveClipMappings[headMoveDir] >= 0) {
                                ImGui::Text("%20s", animClips.at(modSettings.msHeadMoveClipMappings[headMoveDir])->getClipName().c_str());
                            }
                            else {
                                ImGui::Text("%20s", "None");
                            }

                            ImGui::SameLine();
                            ImGui::PushID(buttonId++);
                            if (ImGui::Button("Set##HeadMove")) {
                                modSettings.msHeadMoveClipMappings[headMoveDir] = clipNr;
                            }
                            ImGui::PopID();
                            ImGui::SameLine();
                            ImGui::PushID(buttonId++);
                            if (ImGui::Button("Remove##HeadMove")) {
                                modSettings.msHeadMoveClipMappings[headMoveDir] = -1;
                            }
                            ImGui::PopID();
                        }

                        ImGui::AlignTextToFramePadding();
                        ImGui::Text("Test Left/Right: ");
                        ImGui::SameLine();
                        ImGui::PushItemWidth(150.0f);
                        ImGui::SliderFloat("##HeadLeftRightTest", &settings.isHeadLeftRightMove,
                            -1.0f, 1.0f, "%.2f", flags);
                        ImGui::PopItemWidth();

                        ImGui::AlignTextToFramePadding();
                        ImGui::Text("Test Up/Down:    ");
                        ImGui::SameLine();
                        ImGui::PushItemWidth(150.0f);
                        ImGui::SliderFloat("##HeadUpDownTest", &settings.isHeadUpDownMove,
                            -1.0f, 1.0f, "%.2f", flags);
                        ImGui::PopItemWidth();

                        mCurrentInstance->setInstanceSettings(settings);
                        mCurrentModel->setModelSettings(modSettings);
                    }
                }
            }

            if (ImGui::CollapsingHeader("Model Forward Speed")) {
                size_t numberOfInstances = modInstCamData->micAssimpInstances.size() - 1;

                ModelSettings modSettings;

                if (numberOfInstances > 0 && gameObjectHierarchy.selectedIndex != -1) {
                    mCurrentInstance = gameObjectHierarchy.gameObjects.at(gameObjectHierarchy.selectedIndex).instance;
                    mCurrentModel = mCurrentInstance->getModel();
                    modSettings = mCurrentModel->getModelSettings();

                    if (mCurrentInstance != modInstCamData->micAssimpInstances.at(modInstCamData->micSelectedInstance)) {
                        mCurrentInstance = modInstCamData->micAssimpInstances.at(modInstCamData->micSelectedInstance);
                        mCurrentModel = mCurrentInstance->getModel();
                        modSettings = mCurrentModel->getModelSettings();
                    }
                }

                if (numberOfInstances > 0 && modInstCamData->micSelectedInstance > 0) {
                    ImGui::AlignTextToFramePadding();
                    ImGui::Text("Forward Speed Factor:");
                    ImGui::SameLine();
                    ImGui::PushItemWidth(250.0f);
                    ImGui::SliderFloat("##ModelForwardSpeedFactor", &modSettings.msForwardSpeedFactor,
                        0.0f, 10.0f, "%.2f", flags);
                    ImGui::PopItemWidth();

                    mCurrentModel->setModelSettings(modSettings);
                }
            }

#ifdef GAMEENGINE_PHYSX
            const int physicsSelection = gameObjectHierarchy.selectedIndex;
            const auto physicsInstance = physicsSelection >= 0 &&
                static_cast<size_t>(physicsSelection) < gameObjectHierarchy.gameObjects.size()
                ? gameObjectHierarchy.gameObjects[physicsSelection].instance : nullptr;
            const auto physicsModel = physicsInstance ? physicsInstance->getModel() : nullptr;
            if (physicsModel && ImGui::CollapsingHeader("Model PhysX")) {
                ImGui::PushID(physicsModel.get());
                auto modelSettings = physicsModel->getModelSettings();
                auto& settings = modelSettings.isPhysX;
                constexpr const char* bodies[] = { "None", "Static", "Dynamic Rigid Body", "Kinematic Rigid Body" };
                int body = static_cast<int>(settings.type);
                bool changed = ImGui::Checkbox("Enable PhysX", &settings.enabled);
                ImGui::BeginDisabled(!settings.enabled);
                constexpr const char* roles[] = { "Simulation", "Scene Query", "Trigger" };
                int role = static_cast<int>(settings.role);
                changed |= ImGui::Combo("Shape Role", &role, roles, IM_ARRAYSIZE(roles));
                settings.role = static_cast<PhysicsShapeRole>(role);
                constexpr const char* colliders[] = { "Capsule", "Oriented Box", "Sphere" };
                int collider = settings.collider == PhysicsCollider::box ? 1 : settings.collider == PhysicsCollider::sphere ? 2 : 0;
                changed |= ImGui::Combo("Collider", &collider, colliders, IM_ARRAYSIZE(colliders));
                settings.collider = collider == 1 ? PhysicsCollider::box : collider == 2 ? PhysicsCollider::sphere : PhysicsCollider::capsule;
                if (settings.role != PhysicsShapeRole::sceneQuery) {
                    changed |= ImGui::Checkbox(settings.role == PhysicsShapeRole::trigger ?
                        "Detect Level Overlaps" : "Collide with Level", &settings.collideWithLevel);
                }
                if (settings.role == PhysicsShapeRole::simulation) {
                    changed |= ImGui::Combo("Rigid Body", &body, bodies, IM_ARRAYSIZE(bodies));
                    settings.type = static_cast<PhysicsBodyType>(body);
                    if (settings.type == PhysicsBodyType::dynamicBody) {
                        changed |= ImGui::DragFloat("Mass (kg)", &modelSettings.massPhysX,
                            0.1f, 0.001f, 100000.0f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
                    }
                }
                ImGui::EndDisabled();

                ImGui::Separator();

                if (ImGui::TreeNode("Box Settings")) {
                    auto& low = modelSettings.mManualAabbMinPhysX;
                    auto& high = modelSettings.mManualAabbMaxPhysX;
                    changed |= InputFloatWithArrows("Min X", &low.x, 0.5f);
                    ImGui::SameLine();
                    changed |= InputFloatWithArrows("Max X", &high.x, 0.5f);
                    changed |= InputFloatWithArrows("Min Y", &low.y, 0.5f);
                    ImGui::SameLine();
                    changed |= InputFloatWithArrows("Max Y", &high.y, 0.5f);
                    changed |= InputFloatWithArrows("Min Z", &low.z, 0.5f);
                    ImGui::SameLine();
                    changed |= InputFloatWithArrows("Max Z", &high.z, 0.5f);
                    ImGui::TreePop();
                }
                if (ImGui::TreeNode("Sphere Settings")) {
                    auto& adjustment = modelSettings.BoundingSphereAdjustmentPhysX;
                    changed |= ImGui::DragFloat("Radius", &adjustment.w, 0.01f, 0.001f, 1000.0f,
                        "%.3f", ImGuiSliderFlags_AlwaysClamp);
                    changed |= ImGui::DragFloat3("Center Offset", glm::value_ptr(adjustment), 0.01f);
                    ImGui::TreePop();
                }
                if (ImGui::TreeNode("Capsule Settings")) {
                    auto& dimensions = modelSettings.mCapsuleDimensionsPhysX;
                    auto& offset = modelSettings.mCapsuleOffsetPhysX;
                    glm::ivec2 segments(modelSettings.mCapsuleSegmentsPhysX);
                    changed |= InputFloatWithArrows("Radius", &dimensions.x, 0.5f);
                    changed |= InputFloatWithArrows("Cylinder Height", &dimensions.y, 0.5f);
                    changed |= InputFloatWithArrows("Offset X", &offset.x, 0.5f);
                    changed |= InputFloatWithArrows("Offset Y", &offset.y, 0.5f);
                    changed |= InputFloatWithArrows("Offset Z", &offset.z, 0.5f);
                    changed |= InputIntWithArrows("Hemisphere Segments", &segments.x, 1);
                    changed |= InputIntWithArrows("Longitude Segments", &segments.y, 1);
                    dimensions = glm::max(dimensions, glm::vec2(0.001f));
                    modelSettings.mCapsuleSegmentsPhysX = glm::clamp(segments, glm::ivec2(1, 3), glm::ivec2(32, 64));
                    ImGui::TreePop();
                }
                if (ImGui::TreeNode("Hit Zones")) {
                    auto& zones = modelSettings.msPhysXHitZones;
                    if (ImGui::Button("Add Sphere")) {
                        zones.emplace_back(0.0f, 0.0f, 0.0f, 0.25f);
                        changed = true;
                    }
                    for (std::size_t i = 0; i < zones.size(); ++i) {
                        ImGui::PushID(static_cast<int>(i));
                        ImGui::Text("Sphere %zu", i + 1);
                        ImGui::SameLine();
                        const bool remove = ImGui::SmallButton("Remove");
                        changed |= ImGui::DragFloat3("Center Offset", glm::value_ptr(zones[i]), 0.01f);
                        changed |= ImGui::DragFloat("Radius", &zones[i].w, 0.01f, 0.001f, 1000.0f,
                            "%.3f", ImGuiSliderFlags_AlwaysClamp);
                        ImGui::PopID();
                        if (remove) {
                            zones.erase(zones.begin() + i);
                            changed = true;
                            break;
                        }
                    }
                    ImGui::TreePop();
                }
                if (changed) {
                    physicsModel->setModelSettings(modelSettings);
                    modInstCamData->micSetConfigDirtyCallbackFunction(true);
                }
                ImGui::PopID();
            }
#endif

            if (ImGui::CollapsingHeader("Model Feet Inverse Kinematics")) {
                size_t numberOfInstances = modInstCamData->micAssimpInstances.size() - 1;

                ModelSettings modSettings;

                static std::vector<std::string> nodeNames;

                if (numberOfInstances > 0 && gameObjectHierarchy.selectedIndex != -1) {
                    mCurrentInstance = gameObjectHierarchy.gameObjects.at(gameObjectHierarchy.selectedIndex).instance;
                    mCurrentModel = mCurrentInstance->getModel();
                    modSettings = mCurrentModel->getModelSettings();

                    nodeNames = mCurrentModel->getBoneNameList();

                    ImGui::AlignTextToFramePadding();
                    ImGui::Text("Enable IK:      ");
                    ImGui::SameLine();
                    ImGui::Checkbox("##FeetIK", &renderData->rdEnableFeetIK);

                    ImGui::BeginDisabled(!renderData->rdEnableFeetIK);

                    ImGui::AlignTextToFramePadding();
                    ImGui::Text("IK Iterations:  ");
                    ImGui::SameLine();
                    ImGui::PushItemWidth(300.0f);
                    ImGui::SliderInt("##IKIterations", &renderData->rdNumberOfIkIteratons, 1, 15, "%d", flags);
                    if (ImGui::IsItemDeactivatedAfterEdit()) {
                        modInstCamData->micIkIterationsCallbackFunction(renderData->rdNumberOfIkIteratons);
                    }

                    modSettings = mCurrentModel->getModelSettings();

                    /* read out values to use shorter lines */
                    int leftEffector = modSettings.msFootIKChainPair.at(0).first;
                    int leftRoot = modSettings.msFootIKChainPair.at(0).second;
                    int rightEffector = modSettings.msFootIKChainPair.at(1).first;
                    int rightRoot = modSettings.msFootIKChainPair.at(1).second;

                    bool leftFootChainChanged = false;
                    bool rightFootChainChanged = false;

                    if (!mCurrentModel->getBoneNameList().empty()) {
                        ImGui::Text("                  Effector Node         Root Node");
                        ImGui::AlignTextToFramePadding();
                        ImGui::Text("Left Foot:      ");
                        ImGui::SameLine();
                        ImGui::PushItemWidth(150.0f);
                        if (ImGui::BeginCombo("##LeftFootEffectorCombo",
                            nodeNames.at(leftEffector).c_str())) {
                            for (int i = 0; i < nodeNames.size(); ++i) {
                                const bool isSelected = (leftEffector == i);
                                if (ImGui::Selectable(nodeNames.at(i).c_str(), isSelected)) {
                                    leftEffector = i;
                                    leftFootChainChanged = true;
                                }

                                if (isSelected) {
                                    ImGui::SetItemDefaultFocus();
                                }
                            }
                            ImGui::EndCombo();
                        }
                        ImGui::PopItemWidth();

                        ImGui::SameLine();
                        ImGui::PushItemWidth(150.0f);
                        if (ImGui::BeginCombo("##LeftFootRootCombo",
                            nodeNames.at(leftRoot).c_str())) {
                            for (int i = 0; i < nodeNames.size(); ++i) {
                                const bool isSelected = (leftRoot == i);
                                if (ImGui::Selectable(nodeNames.at(i).c_str(), isSelected)) {
                                    leftRoot = i;
                                    leftFootChainChanged = true;
                                }

                                if (isSelected) {
                                    ImGui::SetItemDefaultFocus();
                                }
                            }
                            ImGui::EndCombo();
                        }
                        ImGui::PopItemWidth();

                        bool leftChainEmpty = modSettings.msFootIKChainNodes.at(0).empty();
                        ImGui::BeginDisabled(leftChainEmpty);

                        ImGui::SameLine();
                        if (ImGui::Button("Clear##LeftFoot")) {
                            leftEffector = 0;
                            leftRoot = 0;
                            modSettings.msFootIKChainNodes.at(0).clear();
                        }
                        ImGui::EndDisabled();

                        ImGui::AlignTextToFramePadding();
                        ImGui::Text("Right Foot:     ");
                        ImGui::SameLine();
                        ImGui::PushItemWidth(150.0f);
                        if (ImGui::BeginCombo("##RightFootEffectorCombo",
                            nodeNames.at(rightEffector).c_str())) {
                            for (int i = 0; i < nodeNames.size(); ++i) {
                                const bool isSelected = (rightEffector == i);
                                if (ImGui::Selectable(nodeNames.at(i).c_str(), isSelected)) {
                                    rightEffector = i;
                                    rightFootChainChanged = true;
                                }

                                if (isSelected) {
                                    ImGui::SetItemDefaultFocus();
                                }
                            }
                            ImGui::EndCombo();
                        }
                        ImGui::PopItemWidth();

                        ImGui::SameLine();
                        ImGui::PushItemWidth(150.0f);
                        if (ImGui::BeginCombo("##RightFootRootCombo",
                            nodeNames.at(rightRoot).c_str())) {
                            for (int i = 0; i < nodeNames.size(); ++i) {
                                const bool isSelected = (rightRoot == i);
                                if (ImGui::Selectable(nodeNames.at(i).c_str(), isSelected)) {
                                    rightRoot = i;
                                    rightFootChainChanged = true;
                                }

                                if (isSelected) {
                                    ImGui::SetItemDefaultFocus();
                                }
                            }
                            ImGui::EndCombo();
                        }
                        ImGui::PopItemWidth();
                    }

                    bool rightChainEmpty = modSettings.msFootIKChainNodes.at(1).empty();
                    ImGui::BeginDisabled(rightChainEmpty);

                    ImGui::SameLine();
                    if (ImGui::Button("Clear##RightFoot")) {
                        rightEffector = 0;
                        rightRoot = 0;
                        modSettings.msFootIKChainNodes.at(1).clear();
                    }

                    ImGui::EndDisabled();

                    ImGui::AlignTextToFramePadding();
                    ImGui::Text("Draw Debbug:    ");
                    ImGui::SameLine();
                    ImGui::Checkbox("##IKDebug", &renderData->rdDrawIKDebugLines);

                    /* write (possibly updated) values back */
                    modSettings.msFootIKChainPair.at(0).first = leftEffector;
                    modSettings.msFootIKChainPair.at(0).second = leftRoot;
                    modSettings.msFootIKChainPair.at(1).first = rightEffector;
                    modSettings.msFootIKChainPair.at(1).second = rightRoot;

                    mCurrentModel->setModelSettings(modSettings);

                    if (leftFootChainChanged) {
                        mCurrentModel->setIkNodeChain(0, leftEffector, leftRoot);
                    }
                    if (rightFootChainChanged) {
                        mCurrentModel->setIkNodeChain(1, rightEffector, rightRoot);
                    }

                    ImGui::EndDisabled();
                }

            }

            if (ImGui::CollapsingHeader("Instances")) {
                bool modelListEmtpy = modInstCamData->micModelList.size() == 1;
                bool nullInstanceSelected = modInstCamData->micSelectedInstance == 0;
                size_t numberOfInstances = modInstCamData->micAssimpInstances.size() - 1;

                ImGui::Text("Total Instances:   %ld", numberOfInstances);

                ImGui::BeginDisabled(modelListEmtpy);

                ImGui::AlignTextToFramePadding();
                ImGui::Text("Select Instance:  ");
                ImGui::SameLine();
                ImGui::PushButtonRepeat(true);
                if (ImGui::ArrowButton("##Left", ImGuiDir_Left) &&
                    gameObjectHierarchy.selectedIndex > 0) {
                    gameObjectHierarchy.selectedIndex--;
                }

                ImGui::BeginDisabled(modelListEmtpy || nullInstanceSelected);

                ImGui::SameLine();
                ImGui::PushItemWidth(30);
                ImGui::DragInt("##SelInst", &modInstCamData->micSelectedInstance, 1, 1,
                    modInstCamData->micAssimpInstances.size() - 1, "%3d", flags);
                ImGui::PopItemWidth();

                /* DragInt does not like clamp flag */
                modInstCamData->micSelectedInstance = std::clamp(modInstCamData->micSelectedInstance, 0,
                    static_cast<int>(modInstCamData->micAssimpInstances.size() - 1));

                ImGui::EndDisabled();

                ImGui::SameLine();
                if (ImGui::ArrowButton("##Right", ImGuiDir_Right) &&
                    gameObjectHierarchy.selectedIndex < gameObjectHierarchy.gameObjects.size() - 1) {
                    gameObjectHierarchy.selectedIndex++;
                }
                ImGui::PopButtonRepeat();

                ImGui::BeginDisabled(modelListEmtpy || nullInstanceSelected);

                InstanceSettings settings;
                if (numberOfInstances > 0 && gameObjectHierarchy.selectedIndex != -1) {
                    mCurrentInstance = gameObjectHierarchy.gameObjects.at(gameObjectHierarchy.selectedIndex).instance;
                    mCurrentModel = mCurrentInstance->getModel();
                    mCurrentModel = modInstCamData->micAssimpInstances.at(modInstCamData->micSelectedInstance)->getModel();
                    mModelHasFaceAnims = mCurrentModel->hasAnimMeshes();

                    settings = modInstCamData->micAssimpInstances.at(modInstCamData->micSelectedInstance)->getInstanceSettings();
                    if (mCurrentInstance != modInstCamData->micAssimpInstances.at(modInstCamData->micSelectedInstance)) {
                        mCurrentInstance = modInstCamData->micAssimpInstances.at(modInstCamData->micSelectedInstance);
                        mCurrentModel = mCurrentInstance->getModel();
                        mModelHasFaceAnims = mCurrentModel->hasAnimMeshes();

                    }
                }

                ImGui::EndDisabled();

                ImGui::EndDisabled();

                std::string baseModelName = "None";
                if (numberOfInstances > 0 && !nullInstanceSelected) {
                    baseModelName = mCurrentInstance->getModel()->getModelFileName();
                }
                ImGui::AlignTextToFramePadding();
                ImGui::Text("Base Model:         %s", baseModelName.c_str());

                ImGui::AlignTextToFramePadding();
                ImGui::Text("Stop Movement:    ");
                ImGui::SameLine();
                ImGui::Checkbox("##StopMovement", &settings.isNoMovement);


                ImGui::AlignTextToFramePadding();
                ImGui::Text("Swap Y/Z axes:    ");
                ImGui::SameLine();
                if (ImGui::Checkbox("##ModelAxisSwap", &settings.isSwapYZAxis) && mCurrentInstance) {
                    auto before = mCurrentInstance->getInstanceSettings();
                    auto after = before;
                    after.isSwapYZAxis = settings.isSwapYZAxis;
                    modInstCamData->micSettingsContainer->applyEditInstanceSettings(mCurrentInstance, after, before);
                    modInstCamData->micSetConfigDirtyCallbackFunction(true);
                }

                auto& history = *modInstCamData->micSettingsContainer;
                const bool canEditPose = renderData->rdApplicationMode == appMode::edit && !nullInstanceSelected &&
                    mCurrentInstance && modInstCamData->micAssimpInstances[modInstCamData->micSelectedInstance] == mCurrentInstance &&
                    !history.poseEditRoot(PoseEditSource::Viewport);
                const auto poseWidget = [&](bool changed) {
                    if (!canEditPose) return;
                    if (ImGui::IsItemActivated()) {
                        if (history.finishPoseEdit(PoseEditSource::Inspector)) modInstCamData->micSetConfigDirtyCallbackFunction(true);
                        history.beginPoseEdit(PoseEditSource::Inspector, mCurrentInstance, modInstCamData->micAssimpInstances);
                    }
                    mPoseWidgetActive |= ImGui::IsItemActive();
                    if (changed) history.previewPoseEdit(PoseEditSource::Inspector, *mCurrentInstance,
                        { settings.isWorldPosition, settings.isWorldRotation, settings.isScale });
                    if (ImGui::IsItemDeactivated() && history.finishPoseEdit(PoseEditSource::Inspector)) {
                        modInstCamData->micSetConfigDirtyCallbackFunction(true);
                    }
                    // The rest of the Inspector writes its settings copy back later in this frame.
                    settings.isWorldPosition = mCurrentInstance->getWorldPosition();
                    settings.isWorldRotation = mCurrentInstance->getRotation();
                    settings.isScale = mCurrentInstance->getScale();
                    };
                ImGui::BeginDisabled(!canEditPose);
                ImGui::AlignTextToFramePadding();
                ImGui::Text("Pos (X/Y/Z):      ");
                ImGui::SameLine();
                poseWidget(ImGui::SliderFloat3("##ModelPos", glm::value_ptr(settings.isWorldPosition),
                    -125.0f, 125.0f, "%.3f", flags));

                ImGui::AlignTextToFramePadding();
                ImGui::Text("Rotation (X/Y/Z): ");
                ImGui::SameLine();
                poseWidget(ImGui::SliderFloat3("##ModelRot", glm::value_ptr(settings.isWorldRotation),
                    -180.0f, 180.0f, "%.3f", flags));

                ImGui::AlignTextToFramePadding();
                ImGui::Text("Scale:            ");
                ImGui::SameLine();
                poseWidget(ImGui::SliderFloat("##ModelScale", &settings.isScale,
                    0.001f, 10.0f, "%.4f", flags));

                ImGui::Text("                  ");
                ImGui::SameLine();
                if (ImGui::Button("Reset Transform##Instance") && canEditPose) {
                    if (history.finishPoseEdit(PoseEditSource::Inspector)) modInstCamData->micSetConfigDirtyCallbackFunction(true);
                    if (history.beginPoseEdit(PoseEditSource::Inspector, mCurrentInstance, modInstCamData->micAssimpInstances)) {
                        history.previewPoseEdit(PoseEditSource::Inspector, *mCurrentInstance, { {0, 0, 0}, {0, 0, 0}, 1 });
                        if (history.finishPoseEdit(PoseEditSource::Inspector)) modInstCamData->micSetConfigDirtyCallbackFunction(true);
                    }
                    settings.isWorldPosition = mCurrentInstance->getWorldPosition();
                    settings.isWorldRotation = mCurrentInstance->getRotation();
                    settings.isScale = mCurrentInstance->getScale();
                }
                ImGui::EndDisabled();

                bool modelIsStatic = false;
                if (mCurrentInstance != nullptr) {
                    std::shared_ptr<AssimpModel> currentModel = mCurrentInstance->getModel();
                    modelIsStatic = !currentModel->hasAnimations();
                }

                size_t numTrees = modInstCamData->micBehaviorData.size();

                //ImGui::BeginDisabled(numTrees == 0);
                if (numTrees == 0) {
                    mSelectedTreeName = "None";
                    mBehaviorManager.reset();
                }
                else {
                    if (mSelectedTreeName.empty() || mSelectedTreeName == "None") {
                        mSelectedTreeName = modInstCamData->micBehaviorData.begin()->first;
                    }
                    if (!mBehaviorManager) {
                        mBehaviorManager = modInstCamData->micBehaviorData.begin()->second;
                    }
                }

                ImGui::BeginDisabled(modelIsStatic);

                ImGui::Text("Model Template:     %s", settings.isNodeTreeName.empty() ? "None" : settings.isNodeTreeName.c_str());
                ImGui::AlignTextToFramePadding();
                ImGui::Text("Change Template:  ");
                ImGui::SameLine();
                ImGui::PushItemWidth(200.0f);
                if (ImGui::BeginCombo("##NodeTreeTemplateCombo", mSelectedTreeName.c_str())) {
                    for (const auto& tree : modInstCamData->micBehaviorData) {
                        const bool isSelected = (tree.first == mSelectedTreeName);
                        if (ImGui::Selectable(tree.first.c_str(), isSelected)) {
                            mSelectedTreeName = tree.first;
                            mBehaviorManager = tree.second;
                        }

                        if (isSelected) {
                            ImGui::SetItemDefaultFocus();
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::PopItemWidth();
                ImGui::SameLine();
                if (ImGui::Button("Set Template##Instance")) {
                    settings.isNodeTreeName = mSelectedTreeName;
                    modInstCamData->micInstanceAddBehaviorCallbackFunction(mCurrentInstance, mBehaviorManager);
                }
                ImGui::SameLine();

                ImGui::EndDisabled();

                bool nodeTreeEmpty = settings.isNodeTreeName.empty();
                ImGui::BeginDisabled(nodeTreeEmpty);

                if (ImGui::Button("Clear Template##Instance")) {
                    modInstCamData->micInstanceDelBehaviorCallbackFunction(mCurrentInstance);
                    settings.isNodeTreeName.clear();

                    /* change data in instance while settngs are used */
                    mCurrentInstance->setInstanceSettings(settings);
                    mCurrentInstance->updateInstanceState(moveState::idle, moveDirection::none);
                    settings = mCurrentInstance->getInstanceSettings();
                }
                ImGui::EndDisabled();

                ImGui::Text("Movement State:     %s", modInstCamData->micMoveStateMap.at(settings.isMoveState).c_str());

                ImGui::BeginDisabled(!mModelHasFaceAnims);

                ImGui::AlignTextToFramePadding();
                ImGui::Text("Face Anim Clip:   ");
                ImGui::SameLine();
                ImGui::PushItemWidth(200.0f);
                if (ImGui::BeginCombo("##FaceAnimClipCombo", modInstCamData->micFaceAnimationNameMap.at(settings.isFaceAnimType).c_str())) {
                    for (unsigned int i = 0; i < modInstCamData->micFaceAnimationNameMap.size(); ++i) {
                        const bool isSelected = (static_cast<int>(settings.isFaceAnimType) == i);

                        if (ImGui::Selectable(modInstCamData->micFaceAnimationNameMap.at(static_cast<faceAnimation>(i)).c_str(), isSelected)) {
                            settings.isFaceAnimWeight = 0.0f;
                            settings.isFaceAnimType = static_cast<faceAnimation>(i);
                        }

                        if (isSelected) {
                            ImGui::SetItemDefaultFocus();
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::PopItemWidth();


                ImGui::AlignTextToFramePadding();
                ImGui::Text("MorphAnim Weight: ");
                ImGui::SameLine();
                ImGui::SliderFloat("##MorphAnimWeight", &settings.isFaceAnimWeight, 0.0f, 1.0f, "%.2f", flags);

                ImGui::EndDisabled();

                ImGui::AlignTextToFramePadding();
                ImGui::Text("Ground Tri:      %10i", settings.isCurrentGroundTriangleIndex);
                ImGui::AlignTextToFramePadding();
                ImGui::Text("Neighbor Tris:   %10li", settings.isNeighborGroundTriangles.size());

                std::vector<int> navTargets = modInstCamData->micGetNavTargetsCallbackFunction();
                size_t numNavTargets = navTargets.size();

                if (mSelectedNavTarget > numNavTargets) {
                    mSelectedNavTarget = 0;
                }

                ImGui::BeginDisabled(numNavTargets == 0 || modelIsStatic);

                ImGui::AlignTextToFramePadding();
                ImGui::Text("Enable Navigation:");
                ImGui::SameLine();
                ImGui::Checkbox("##EnableNavInstance", &settings.isNavigationEnabled);

                ImGui::BeginDisabled(!settings.isNavigationEnabled);

                ImGui::AlignTextToFramePadding();
                ImGui::Text("Nav Target:      %10i", settings.isPathTargetInstance);
                ImGui::AlignTextToFramePadding();
                ImGui::Text("Nav Targets:      ");
                ImGui::SameLine();

                if (numNavTargets > 0) {
                    ImGui::PushItemWidth(250.0f);
                    if (ImGui::BeginCombo("##NavTargetCombo",
                        std::to_string(navTargets.at(mSelectedNavTarget)).c_str())) {
                        for (int i = 0; i < numNavTargets; ++i) {
                            const bool isSelected = (mSelectedNavTarget == i);
                            if (ImGui::Selectable(std::to_string(navTargets.at(i)).c_str(), isSelected)) {
                                mSelectedNavTarget = i;
                            }

                            if (isSelected) {
                                ImGui::SetItemDefaultFocus();
                            }
                        }
                        ImGui::EndCombo();
                    }
                    ImGui::PopItemWidth();

                    ImGui::SameLine();

                    if (ImGui::Button("Set##Target")) {
                        settings.isPathTargetInstance = navTargets.at(mSelectedNavTarget);
                    }
                    ImGui::SameLine();

                    bool noTargetSelected = (settings.isPathTargetInstance == -1);
                    ImGui::BeginDisabled(noTargetSelected);

                    if (ImGui::Button("Clear##Target")) {
                        settings.isPathTargetInstance = -1;
                    }

                    ImGui::EndDisabled();

                    ImGui::Text("                  ");
                    ImGui::SameLine();
                    if (ImGui::Button("Center Target##NavTarget")) {
                        std::shared_ptr<AssimpInstance> instance =
                            modInstCamData->micAssimpInstances.at(navTargets.at(mSelectedNavTarget));
                        modInstCamData->micInstanceCenterCallbackFunction(instance);
                    }
                }
                else {
                    ImGui::Text("None");
                }

                ImGui::EndDisabled();

                ImGui::EndDisabled();

                //ImGui::EndDisabled();

                if (numberOfInstances > 0) {
                    mCurrentInstance->setInstanceSettings(settings);
                }
            }

            if (ImGui::CollapsingHeader("Node Tree Template")) {
                ImGuiInputTextFlags textinputFlags = ImGuiInputTextFlags_CharsNoBlank | ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackCharFilter;

                bool showDuplicateNameDialog = false;

                ImGui::AlignTextToFramePadding();
                ImGui::Text("Tree Template Name: ");
                ImGui::SameLine();
                ImGui::PushItemWidth(150.0f);
                if (ImGui::InputText("##TreeTemplateName", &mNewTreeName, textinputFlags, nameInputFilter)) {
                    if (modInstCamData->micBehaviorData.count(mNewTreeName) > 0) {
                        showDuplicateNameDialog = true;
                    }
                }
                ImGui::PopItemWidth();
                ImGui::SameLine();
                if (ImGui::Button("Create Tree Template")) {
                    if (modInstCamData->micBehaviorData.count(mNewTreeName) > 0) {
                        showDuplicateNameDialog = true;
                    }
                    else {
                        modInstCamData->micBehaviorData[mNewTreeName] = modInstCamData->micCreateEmptyNodeGraphCallbackFunction();
                        modInstCamData->micBehaviorData[mNewTreeName]->getBehaviorData()->bdName = mNewTreeName;
                    }
                }

                if (showDuplicateNameDialog) {
                    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
                    ImGui::OpenPopup("Duplicate Tree Template Name");
                    showDuplicateNameDialog = false;
                }

                if (ImGui::BeginPopupModal("Duplicate Tree Template Name", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
                    ImGui::Text("Tree Template Name '%s' alread exists!", mNewTreeName.c_str());

                    /* cheating a bit to get buttons more to the center */
                    ImGui::Indent();
                    ImGui::Indent();
                    ImGui::Indent();
                    ImGui::Indent();
                    ImGui::Indent();
                    if (ImGui::Button("OK") || ImGui::IsKeyPressed(ImGui::GetKeyIndex(ImGuiKey_Enter))) {
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::EndPopup();
                }

                unsigned int buttonId = 0;
                bool showDeleteRequest = false;

                for (auto iter = modInstCamData->micBehaviorData.begin(); iter != modInstCamData->micBehaviorData.end(); /* done while erasing */) {
                    std::string treeName = (*iter).first;
                    std::shared_ptr<BehaviorData> treeData = (*iter).second->getBehaviorData();

                    size_t nodeSize = treeData->bdGraphNodes.size();
                    size_t linkSize = treeData->bdGraphLinks.size();
                    ImGui::AlignTextToFramePadding();
                    ImGui::Text("%8s: %lu node%s, %lu link%s", treeName.c_str(), nodeSize, nodeSize == 1 ? "" : "s",
                        linkSize, linkSize == 1 ? "" : "s");

                    ImGui::SameLine();
                    ImGui::PushID(buttonId++);
                    if (ImGui::Button("Edit Template##TreeTemplate")) {
                        modInstCamData->micEditNodeGraphCallbackFunction(treeName);
                    }
                    ImGui::PopID();
                    ImGui::SameLine();
                    ImGui::PushID(buttonId++);
                    if (ImGui::Button("Remove Template##TreeTemplate")) {
                        /* delete empty trees without rquest */
                        if (nodeSize > 1) {
                            mTreeToDelete = treeName;
                            showDeleteRequest = true;
                            ++iter;
                        }
                        else {
                            iter = modInstCamData->micBehaviorData.erase(iter);
                            modInstCamData->micPostNodeTreeDelBehaviorCallbackFunction(treeName);
                        }
                    }
                    else {
                        ++iter;
                    }
                    ImGui::PopID();
                }

                if (showDeleteRequest) {
                    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
                    ImGui::OpenPopup("Delete Tree Template?");
                    showDeleteRequest = false;
                }

                if (ImGui::BeginPopupModal("Delete Tree Template?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
                    ImGui::Text(" Delete Tree Template '%s'?  ", mTreeToDelete.c_str());

                    /* cheating a bit to get buttons more to the center */
                    ImGui::Indent();
                    if (ImGui::Button("OK") || ImGui::IsKeyPressed(ImGui::GetKeyIndex(ImGuiKey_Enter))) {
                        modInstCamData->micBehaviorData.erase(mTreeToDelete);
                        modInstCamData->micPostNodeTreeDelBehaviorCallbackFunction(mTreeToDelete);
                        ImGui::CloseCurrentPopup();
                    }

                    ImGui::SameLine();
                    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGui::GetKeyIndex(ImGuiKey_Escape))) {
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::EndPopup();
                }
            }

            if (ImGui::CollapsingHeader("Interaction")) {
                ImGui::AlignTextToFramePadding();
                ImGui::Text("Interaction:           ");
                ImGui::SameLine();
                ImGui::Checkbox("##EnableInteraction", &renderData->rdInteraction);

                ImGui::BeginDisabled(!renderData->rdInteraction);

                ImGui::AlignTextToFramePadding();
                ImGui::Text("Number Of Candidates:   %li", renderData->rdNumberOfInteractionCandidates);
                ImGui::AlignTextToFramePadding();
                ImGui::Text("Interaction Candidate:  %i", renderData->rdInteractWithInstanceId);

                ImGui::AlignTextToFramePadding();
                ImGui::Text("Min Interaction Range: ");
                ImGui::SameLine();
                ImGui::PushItemWidth(200.0f);
                ImGui::SliderFloat("##MinInteractionRange", &renderData->rdInteractionMinRange, 0.0f, 20.0f, "%.3f", flags);
                ImGui::PopItemWidth();

                if (renderData->rdInteractionMinRange > renderData->rdInteractionMaxRange) {
                    renderData->rdInteractionMaxRange = renderData->rdInteractionMinRange;
                }

                ImGui::AlignTextToFramePadding();
                ImGui::Text("Max Interaction Range: ");
                ImGui::SameLine();
                ImGui::PushItemWidth(200.0f);
                ImGui::SliderFloat("##MaxInteractionRange", &renderData->rdInteractionMaxRange, 0.0f, 20.0f, "%.3f", flags);
                ImGui::PopItemWidth();

                if (renderData->rdInteractionMaxRange < renderData->rdInteractionMinRange) {
                    renderData->rdInteractionMinRange = renderData->rdInteractionMaxRange;
                }

                ImGui::AlignTextToFramePadding();
                ImGui::Text("Interaction FOV:       ");
                ImGui::SameLine();
                ImGui::PushItemWidth(200.0f);
                ImGui::SliderFloat("##InteractionFOV", &renderData->rdInteractionFOV, 30.0f, 60.0f, "%.3f", flags);
                ImGui::PopItemWidth();

                ImGui::NewLine();

                ImGui::AlignTextToFramePadding();
                ImGui::Text("Draw Interaction Range:");
                ImGui::SameLine();
                ImGui::Checkbox("##DrawInteractionRange", &renderData->rdDrawInteractionRange);

                ImGui::AlignTextToFramePadding();
                ImGui::Text("Draw Interaction FOV:  ");
                ImGui::SameLine();
                ImGui::Checkbox("##DrawInteractionFOV", &renderData->rdDrawInteractionFOV);

                ImGui::AlignTextToFramePadding();
                ImGui::Text("Draw Interaction Debug:");
                ImGui::SameLine();
                if (ImGui::RadioButton("None##Interaction",
                    renderData->rdDrawInteractionAABBs == interactionDebugDraw::none)) {
                    renderData->rdDrawInteractionAABBs = interactionDebugDraw::none;
                }
                ImGui::SameLine();
                if (ImGui::RadioButton("All in Range##Interaction",
                    renderData->rdDrawInteractionAABBs == interactionDebugDraw::distance)) {
                    renderData->rdDrawInteractionAABBs = interactionDebugDraw::distance;
                }
                ImGui::Text("                       ");
                ImGui::SameLine();
                if (ImGui::RadioButton("Correct Facing##Interaction",
                    renderData->rdDrawInteractionAABBs == interactionDebugDraw::facingTowardsUs)) {
                    renderData->rdDrawInteractionAABBs = interactionDebugDraw::facingTowardsUs;
                }
                ImGui::SameLine();
                if (ImGui::RadioButton("Nearest Candidata##Interaction",
                    renderData->rdDrawInteractionAABBs == interactionDebugDraw::nearestCandidate)) {
                    renderData->rdDrawInteractionAABBs = interactionDebugDraw::nearestCandidate;
                }

                ImGui::EndDisabled();
            }

            if (ImGui::CollapsingHeader("Navigation")) {
                ImGui::AlignTextToFramePadding();
                ImGui::Text("Enable Navigation:     ");
                ImGui::SameLine();
                ImGui::Checkbox("##EnableNavGlobal", &renderData->rdEnableNavigation);
            }
        }
        ImGui::EndChild();
    }

    ImGui::End();
}

void InspectorWindow::drawAudioFileDialog() {
    auto* dialog = ImGuiFileDialog::Instance();
    if (!dialog->Display("ChooseAudioSourceFile")) return;
    if (dialog->IsOk() && modInstCamData) {
        const auto filename = dialog->GetFilePathName();
        const std::filesystem::path path(std::u8string(filename.begin(), filename.end()));
        const auto relative = path.lexically_relative(std::filesystem::current_path());
        const auto text = (relative.empty() ? path : relative).generic_u8string();
        if (!mAudioFileAsset.empty()) {
            auto& assets = modInstCamData->micSoundAssets;
            if (const auto it = assets.find(mAudioFileAsset); it != assets.end()) {
                const std::string file(text.begin(), text.end());
                auto& files = it->second.files;
                if (std::find(files.begin(), files.end(), file) == files.end()) files.push_back(file);
                if (auto* audio = modInstCamData->micAudioManager) audio->setSoundAssets(assets);
                modInstCamData->micSetConfigDirtyCallbackFunction(true);
            }
        } else if (const auto instance = mAudioFileTarget.lock()) {
            const auto& instances = modInstCamData->micAssimpInstances;
            const auto old = instance->getInstanceSettings();
            if (std::find(instances.begin(), instances.end(), instance) != instances.end() &&
                old.isAudioSources.contains(mAudioFileSource)) {
                auto settings = old;
                settings.isAudioSources.at(mAudioFileSource).file.assign(text.begin(), text.end());
                instance->setInstanceSettings(settings);
                modInstCamData->micSettingsContainer->applyEditInstanceSettings(instance, settings, old);
                modInstCamData->micSetConfigDirtyCallbackFunction(true);
            }
        }
    }
    dialog->Close();
    mAudioFileTarget.reset();
    mAudioFileSource.clear();
    mAudioFileAsset.clear();
}

namespace {
constexpr const char* audioStates[] = {"idle", "walk", "run", "hop", "jump", "punch", "pick", "roll", "kick", "interact", "wave"};

bool chooseSoundAsset(const char* label, const SoundAssetMap& assets, std::string& value) {
    bool changed = false;
    if (ImGui::BeginCombo(label, value.empty() ? "(none)" : value.c_str())) {
        if (ImGui::Selectable("(none)", value.empty())) { value.clear(); changed = true; }
        for (const auto& [name, asset] : assets) {
            if (ImGui::Selectable(name.c_str(), value == name)) { value = name; changed = true; }
        }
        ImGui::EndCombo();
    }
    if (!value.empty() && !assets.contains(value)) ImGui::TextDisabled("Missing sound asset");
    return changed;
}

void openAudioPicker() {
    IGFD::FileDialogConfig config;
    config.path = "assets";
    config.countSelectionMax = 1;
    config.flags = ImGuiFileDialogFlags_Modal;
    ImGuiFileDialog::Instance()->OpenDialog("ChooseAudioSourceFile", "Choose Audio File",
        "Audio{.wav,.ogg,.mp3,.flac}", config);
}
}

void InspectorWindow::drawSoundAssets() {
    if (!ImGui::CollapsingHeader("Sound Assets (scene)")) return;
    auto& assets = modInstCamData->micSoundAssets;
    ImGui::TextWrapped("Reusable file collections. Each new playback picks one variant.");
    ImGui::InputTextWithHint("##newSoundAsset", "e.g. steps.metal", &mNewSoundAssetName);
    ImGui::SameLine();
    bool changed = false;
    ImGui::BeginDisabled(mNewSoundAssetName.find_first_not_of(" \t") == std::string::npos ||
                         mNewSoundAssetName.find("##") != std::string::npos || assets.contains(mNewSoundAssetName));
    if (ImGui::Button("Add Asset")) {
        assets.try_emplace(mNewSoundAssetName);
        mNewSoundAssetName.clear();
        changed = true;
    }
    ImGui::EndDisabled();
    std::string remove;
    for (auto& [name, asset] : assets) {
        if (!ImGui::TreeNode(name.c_str(), "%s (%zu)", name.c_str(), asset.files.size())) continue;
        if (ImGui::Button("Add Variant...")) {
            mAudioFileAsset = name;
            mAudioFileTarget.reset();
            openAudioPicker();
        }
        int removeVariant = -1;
        for (std::size_t i = 0; i < asset.files.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::SmallButton("Remove")) removeVariant = static_cast<int>(i);
            ImGui::SameLine();
            ImGui::TextWrapped("%s", asset.files[i].c_str());
            ImGui::PopID();
        }
        if (removeVariant >= 0) {
            asset.files.erase(asset.files.begin() + removeVariant);
            changed = true;
        }
        if (ImGui::Button("Delete Asset")) ImGui::OpenPopup("Delete sound asset?");
        if (ImGui::BeginPopupModal("Delete sound asset?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted("Sources referencing this asset fall back to their direct file, if set.");
            if (ImGui::Button("Delete")) { remove = name; ImGui::CloseCurrentPopup(); }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        ImGui::TreePop();
    }
    if (!remove.empty()) { assets.erase(remove); changed = true; }
    if (changed) {
        if (auto* audio = modInstCamData->micAudioManager) audio->setSoundAssets(assets);
        modInstCamData->micSetConfigDirtyCallbackFunction(true);
    }
}

void InspectorWindow::drawAudioSurfaces() {
    const int selected = levelHierarchy.selectedIndex;
    if (!modInstCamData || selected < 0 || static_cast<std::size_t>(selected) >= levelHierarchy.levels.size()) return;
    const auto& level = levelHierarchy.levels[selected].level;
    if (!level) return;
    if (ImGui::Begin("Inspector")) {
        ImGui::Text("Level: %s", selFilename.c_str());
        ImGui::Checkbox("Show acoustic surface overlay", &renderData->rdDrawAudioSurfaces);
        ImGui::TextWrapped("Assign a footstep asset and three wall transmission gains (low, mid, high) to imported materials.");
        drawSoundAssets();
        std::set<std::string> materials;
        for (std::size_t i = 0; i < level->getLevelMeshes().size(); ++i) materials.insert(level->getMeshMaterial(i));
        auto settings = level->getLevelSettings();
        bool changed = false;
        for (const auto& name : materials) {
            ImGui::PushID(name.c_str());
            if (ImGui::TreeNode("##material", "%s", name.c_str())) {
                const auto existing = settings.lsAudioSurfaces.find(name);
                if (existing == settings.lsAudioSurfaces.end()) {
                    if (ImGui::Button("Configure surface")) { settings.lsAudioSurfaces.try_emplace(name); changed = true; }
                } else {
                    auto& surface = existing->second;
                    changed |= chooseSoundAsset("Footstep asset", modInstCamData->micSoundAssets, surface.footstepAsset);
                    int preset = -1;
                    const char* materials[] = {"Concrete", "Wood", "Metal", "Glass", "Fabric"};
                    if (ImGui::Combo("Apply transmission preset", &preset, materials, IM_ARRAYSIZE(materials))) {
                        constexpr glm::vec3 bands[] = {{.32f,.12f,.035f}, {.55f,.34f,.15f}, {.18f,.08f,.055f}, {.75f,.54f,.33f}, {.68f,.36f,.15f}};
                        surface.transmission = bands[preset];
                        changed = true;
                    }
                    changed |= ImGui::SliderFloat3("Transmission", glm::value_ptr(surface.transmission), 0.0f, 1.0f,
                                                   "%.3f", ImGuiSliderFlags_AlwaysClamp);
                    changed |= ImGui::ColorEdit3("Overlay color", glm::value_ptr(surface.color));
                    if (ImGui::Button("Reset surface")) { settings.lsAudioSurfaces.erase(existing); changed = true; }
                }
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
        if (changed) {
            level->setLevelSettings(std::move(settings));
            modInstCamData->micSetConfigDirtyCallbackFunction(true);
        }
    }
    ImGui::End();
}

void InspectorWindow::drawAudioSources() {
    const int index = gameObjectHierarchy.selectedIndex;
    if (!modInstCamData || index < 0 || static_cast<std::size_t>(index) >= gameObjectHierarchy.gameObjects.size()) return;
    const auto instance = gameObjectHierarchy.gameObjects[index].instance;
    if (!instance || !ImGui::CollapsingHeader("Audio Sources")) return;

    auto* audio = modInstCamData->micAudioManager;
    const auto old = instance->getInstanceSettings();
    auto settings = old;
    bool changed = false;
    auto before = old;
    std::string removed;
    ImGui::PushID(instance.get());
    ImGui::TextUnformatted("Configure sources per GameObject. Preview plays once in the editor.");
    ImGui::Checkbox("Show 3D source ranges", &renderData->rdDrawAudioRanges);
    if (renderData->rdDrawAudioRanges) ImGui::TextUnformatted("Green: minimum distance. Orange: maximum distance.");
    ImGui::InputTextWithHint("##newAudioSource", nullptr, &mNewAudioSourceName);
    ImGui::SameLine();
    ImGui::BeginDisabled(mNewAudioSourceName.find_first_not_of(" \t") == std::string::npos ||
                         mNewAudioSourceName.find("##") != std::string::npos ||
                         settings.isAudioSources.contains(mNewAudioSourceName));
    if (ImGui::Button("Add Source")) {
        settings.isAudioSources.try_emplace(mNewAudioSourceName);
        mNewAudioSourceName.clear();
        changed = true;
    }
    ImGui::EndDisabled();

    bool liveEdit = false;
    for (auto& [name, source] : settings.isAudioSources) {
        ImGui::PushID(name.c_str());
        const bool open = ImGui::TreeNode("##source", "%s", name.c_str());
        if (!open) {
            ImGui::PopID();
            continue;
        }
        const auto slider = [&](bool edited) {
            if (ImGui::IsItemActivated()) mAudioSliderBefore = old.isAudioSources.contains(name) ? old.isAudioSources.at(name) : source;
            liveEdit |= edited;
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                before.isAudioSources.at(name) = mAudioSliderBefore;
                changed = true;
            }
        };
        static const char* types[] = {"3D Sound", "3D Dialog", "2D Dialog", "2D Music"};
        int type = static_cast<int>(source.type);
        if (ImGui::Combo("Type", &type, types, IM_ARRAYSIZE(types))) {
            source.type = static_cast<AudioSourceType>(type);
            changed = true;
        }
        ImGui::TextWrapped("File: %s", source.file.empty() ? "(none)" : source.file.c_str());
        if (ImGui::Button("Choose Audio File...")) {
            mAudioFileTarget = instance;
            mAudioFileSource = name;
            mAudioFileAsset.clear();
            openAudioPicker();
        }
        changed |= chooseSoundAsset("Sound asset", modInstCamData->micSoundAssets, source.asset);
        if (ImGui::BeginCombo("Loop while activity", source.stateLoop.empty() ? "(disabled)" : source.stateLoop.c_str())) {
            if (ImGui::Selectable("(disabled)", source.stateLoop.empty())) { source.stateLoop.clear(); changed = true; }
            for (const auto* state : audioStates) {
                if (ImGui::Selectable(state, source.stateLoop == state)) { source.stateLoop = state; changed = true; }
            }
            ImGui::EndCombo();
        }
        ImGui::BeginDisabled(!source.stateLoop.empty());
        if (ImGui::InputTextWithHint("Event", "footstep / enter.jump / custom", &source.event)) changed = true;
        if (ImGui::BeginCombo("Event presets", "Choose a preset...")) {
            for (const auto* event : {"footstep", "footstep.walk", "footstep.run", "land", "collision.begin", "collision.object", "collision.level", "trigger.enter", "trigger.exit"}) {
                if (ImGui::Selectable(event, source.event == event)) { source.event = event; changed = true; }
            }
            for (const auto* state : audioStates) {
                for (const auto* prefix : {"enter.", "leave."}) {
                    const auto event = std::string(prefix) + state;
                    if (ImGui::Selectable(event.c_str(), source.event == event)) { source.event = event; changed = true; }
                }
            }
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        constexpr auto clamp = ImGuiSliderFlags_AlwaysClamp;
        slider(ImGui::SliderFloat("Volume", &source.volume, 0.0f, 2.0f, "%.2f", clamp));
        ImGui::BeginDisabled(!source.stateLoop.empty() || !source.event.empty());
        changed |= ImGui::Checkbox("Loop", &source.loop);
        changed |= ImGui::Checkbox("Play on entering Play mode", &source.playOnStart);
        ImGui::EndDisabled();
        if (source.isSpatial()) {
            slider(ImGui::DragFloat("Min. distance (m)", &source.minDistance, 0.1f, 0.1f, 9999.0f, "%.1f", clamp));
            slider(ImGui::DragFloat("Max. distance (m)", &source.maxDistance, 0.1f, 0.2f, 10000.0f, "%.1f", clamp));
            if (source.maxDistance < source.minDistance + 0.1f) source.maxDistance = source.minDistance + 0.1f;
            slider(ImGui::SliderFloat("Doppler", &source.doppler, 0.0f, 2.0f, "%.2f", clamp));
            slider(ImGui::DragFloat3("World offset (m)", glm::value_ptr(source.offset), 0.05f));
            changed |= ImGui::Checkbox("Wall occlusion (PhysX)", &source.occlusion);
        }
        ImGui::BeginDisabled(!audio || !audio->isInitialized() || (source.file.empty() && source.asset.empty()));
        if (ImGui::Button("Preview")) audio->playSource(instance, name);
        ImGui::SameLine();
        if (ImGui::Button("Stop Preview")) audio->stopSource(*instance, name);
        ImGui::EndDisabled();
        if (audio && audio->getSourceState(*instance, name) == AudioManager::SourceState::loadFailed) {
            ImGui::TextUnformatted("No playable file. Check the asset variants, file path and format.");
        }
        if (ImGui::Button("Remove Source")) removed = name;
        ImGui::TreePop();
        ImGui::PopID();

        ImGui::Separator();
    }
    if (ImGui::TreeNode("Animation Audio Events")) {
        ImGui::TextWrapped("A marker fires when the dominant clip crosses its normalized timeline position.");
        const auto model = instance->getModel();
        if (model) {
            const auto& clips = model->getAnimClips();
            if (!clips.empty() && ImGui::Button("Add Marker")) { settings.isAudioAnimationMarkers.emplace_back(); changed = true; }
            int erase = -1;
            for (std::size_t i = 0; i < settings.isAudioAnimationMarkers.size(); ++i) {
                auto& marker = settings.isAudioAnimationMarkers[i];
                ImGui::PushID(static_cast<int>(i));
                const auto label = marker.clip >= 0 && static_cast<std::size_t>(marker.clip) < clips.size() ?
                    clips[marker.clip]->getClipName() : std::string("(missing clip)");
                if (ImGui::BeginCombo("Clip", label.c_str())) {
                    for (std::size_t c = 0; c < clips.size(); ++c) {
                        ImGui::PushID(static_cast<int>(c));
                        if (ImGui::Selectable(clips[c]->getClipName().c_str(), marker.clip == c)) {
                            marker.clip = static_cast<int>(c);
                            changed = true;
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndCombo();
                }
                changed |= ImGui::SliderFloat("Phase", &marker.phase, 0.0f, 1.0f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
                changed |= ImGui::InputText("Event name", &marker.event);
                ImGui::BeginDisabled(!audio || marker.event.empty());
                if (ImGui::Button("Trigger Event") && !audio->emitEvent(instance, marker.event)) {
                    Logger::log(1, "Audio: no source responds to '%s'\n", marker.event.c_str());
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                if (ImGui::Button("Remove Marker")) erase = static_cast<int>(i);
                ImGui::Separator();
                ImGui::PopID();
            }
            if (erase >= 0) { settings.isAudioAnimationMarkers.erase(settings.isAudioAnimationMarkers.begin() + erase); changed = true; }
        }
        ImGui::TreePop();
    }
    if (ImGui::TreeNode("Gameplay Animation Events")) {
        ImGui::TextWrapped("Explicit clips emit markers by default. Include Mixer opts in to the dominant clip during stable locomotion/action playback.");
        const auto model = instance->getModel();
        if (model) {
            const auto& clips = model->getAnimClips();
            auto& markers = settings.isGameplayAnimationMarkers;
            ImGui::BeginDisabled(clips.empty() || markers.size() >= MaxGameplayAnimationMarkers);
            if (ImGui::Button("Add Marker")) { markers.push_back({0, 0.5f, "Event"}); changed = true; }
            ImGui::EndDisabled();
            std::optional<std::size_t> erase;
            for (std::size_t i = 0; i < markers.size(); ++i) {
                auto& marker = markers[i];
                ImGui::PushID(static_cast<int>(i));
                const auto label = marker.clip < clips.size() ? clips[marker.clip]->getClipName() : std::string("(missing clip)");
                if (ImGui::BeginCombo("Clip", label.c_str())) {
                    for (std::size_t c = 0; c < clips.size(); ++c) {
                        ImGui::PushID(static_cast<int>(c));
                        if (ImGui::Selectable(clips[c]->getClipName().c_str(), marker.clip == c)) {
                            marker.clip = static_cast<unsigned>(c); changed = true;
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndCombo();
                }
                changed |= ImGui::SliderFloat("Phase", &marker.phase, 0, 1, "%.3f", ImGuiSliderFlags_AlwaysClamp);
                changed |= ImGui::InputText("Event name", &marker.name);
                changed |= ImGui::Checkbox("Include Mixer", &marker.includeMixer);
                if (!scripting::IsValidName(marker.name) || marker.name.size() > 96 || marker.name == "AnimationFinished")
                    ImGui::TextDisabled("Use an identifier other than AnimationFinished (max. 96 bytes).");
                if (ImGui::SmallButton("Remove Marker")) erase = i;
                ImGui::Separator();
                ImGui::PopID();
            }
            if (erase) { markers.erase(markers.begin() + *erase); changed = true; }
        }
        ImGui::TreePop();
    }
    if (!removed.empty()) {
        settings.isAudioSources.erase(removed);
        changed = true;
    }
    if (changed || liveEdit) {
        instance->setInstanceSettings(settings);
        modInstCamData->micSetConfigDirtyCallbackFunction(true);
    }
    if (changed) modInstCamData->micSettingsContainer->applyEditInstanceSettings(instance, settings, before);
    ImGui::PopID();
}

int InspectorWindow::nameInputFilter(ImGuiInputTextCallbackData* data) {
    ImWchar c = data->EventChar;
    if (std::isdigit(c) || std::isalnum(c) || c == '-' || c == '_') {
        return 0;
    }
    return 1;
}
