#include <string>
#include <limits>

#include <glm/glm.hpp>
#include <glm/gtx/string_cast.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>
#include <misc/cpp/imgui_stdlib.h> // ImGui::InputText with std::string

#include <ImGuiFileDialog.h>

#include <imnodes.h>

#include <filesystem>

#include "UserInterface.h"
#include "CommandBuffer.h"
#include "../model/AssimpAnimClip.h"
#include "../model/AssimpSettingsContainer.h"
#include "../model/ModelSettings.h"
#include "../model/LevelSettings.h"
#include "../tools/Logger.h"
#include "../octree/BoundingBox3D.h"
#include "../tools/Tools.h"
#include "../tools/Controls.h"
#include "../editor/user_interface_globals.h"

#include "imgui_internal.h"

bool UserInterface::init(VkRenderData& renderData) {
  IMGUI_CHECKVERSION();

  ImGui::CreateContext();
  ImGuiIO& imguiIo = ImGui::GetIO();
  imguiIo.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
  imguiIo.ConfigDockingWithShift = false;

  ImNodes::CreateContext();

  std::vector<VkDescriptorPoolSize> imguiPoolSizes =
  {
    { VK_DESCRIPTOR_TYPE_SAMPLER, 1000 },
    { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1000 },
    { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1000 },
    { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1000 },
    { VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 1000 },
    { VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 1000 },
    { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1000 },
    { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1000 },
    { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1000 },
    { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 1000 },
    { VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1000 }
  };

  VkDescriptorPoolCreateInfo imguiPoolInfo{};
  imguiPoolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
  imguiPoolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
  imguiPoolInfo.maxSets = 1000;
  imguiPoolInfo.poolSizeCount = static_cast<uint32_t>(imguiPoolSizes.size());
  imguiPoolInfo.pPoolSizes = imguiPoolSizes.data();

  VkResult result = vkCreateDescriptorPool(renderData.rdVkbDevice.device, &imguiPoolInfo, nullptr, &renderData.rdImguiDescriptorPool);
  if (result != VK_SUCCESS) {
    Logger::log(1, "%s error: could not init ImGui descriptor pool \n", __FUNCTION__);
    return false;
  }

  if (!ImGui_ImplGlfw_InitForVulkan(renderData.rdWindow, true)) {
    Logger::log(1, "%s error: could not init ImGui GLFW for Vulkan \n", __FUNCTION__);
    return false;
  }

  ImGui_ImplVulkan_InitInfo imguiIinitInfo{};
  imguiIinitInfo.Instance = renderData.rdVkbInstance.instance;
  imguiIinitInfo.PhysicalDevice = renderData.rdVkbPhysicalDevice.physical_device;
  imguiIinitInfo.Device = renderData.rdVkbDevice.device;
  imguiIinitInfo.Queue = renderData.rdGraphicsQueue;
  imguiIinitInfo.DescriptorPool = renderData.rdImguiDescriptorPool;
  imguiIinitInfo.MinImageCount = 2;
  imguiIinitInfo.ImageCount = static_cast<uint32_t>(renderData.rdSwapchainImages.size());
  imguiIinitInfo.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
  //  imguiIinitInfo.RenderPass = renderData.rdImGuiRenderpass;

  //=======================================================================================================
   //=======================================================================================================

  if (!ImGui_ImplVulkan_Init(&imguiIinitInfo, renderData.rdRenderpass)) {
      Logger::log(1, "%s error: could not init ImGui for Vulkan \n", __FUNCTION__);
      return false;
  }

  ImGuiIO& io1 = ImGui::GetIO();
  if (io1.Fonts->Fonts.empty()) {
      io1.Fonts->AddFontDefault();
  }

  {
      VkCommandPool uploadPool = renderData.rdCommandPool;
      VkCommandBuffer cmd = CommandBuffer::createSingleShotBuffer(renderData, uploadPool);
      if (cmd == VK_NULL_HANDLE) {
          Logger::log(1, "%s error: could not create single shot cmd buffer for ImGui font upload\n", __FUNCTION__);
          return false;
      }

      ImGui_ImplVulkan_CreateFontsTexture(cmd);

      if (!CommandBuffer::submitSingleShotBuffer(renderData, uploadPool, cmd, renderData.rdGraphicsQueue)) {
          Logger::log(1, "%s error: could not submit font upload command buffer\n", __FUNCTION__);
          return false;
      }

      ImGui_ImplVulkan_DestroyFontUploadObjects();
  }

  //=======================================================================================================
  //=======================================================================================================

  ImGui::StyleColorsDark();
  ImNodes::StyleColorsDark();

  
  /* Use CTRL to detach links */
  ImNodesIO& io = ImNodes::GetIO();
  io.LinkDetachWithModifierClick.Modifier = &ImGui::GetIO().KeyCtrl;

  return true;
}

void UserInterface::createFrame(VkRenderData &renderData) {
  ImGui_ImplVulkan_NewFrame();
  ImGui_ImplGlfw_NewFrame();
  ImGui::NewFrame();

  
 ImGuiID dockspaceId = ImGui::DockSpaceOverViewport(
      ImGui::GetMainViewport(),
      ImGuiDockNodeFlags_NoDockingInCentralNode |
      ImGuiDockNodeFlags_PassthruCentralNode
  );
  
  if (!mHideEditor) {
      inspectorWindow.createFrame();
      projectWindow.createFrame();
      createPositionsWindow(renderData, *modInstCamData);
  }

  if (ImGuiDockNode* centralNode =
      ImGui::DockBuilderGetCentralNode(dockspaceId)) {

      const ImVec2 mainPos = ImGui::GetMainViewport()->Pos;

      // Position relativ zum Hauptfenster.
      renderData.rdSceneViewportPos = glm::vec2(
          centralNode->Pos.x - mainPos.x,
          centralNode->Pos.y - mainPos.y
      );

      renderData.rdSceneViewportSize = glm::vec2(
          centralNode->Size.x,
          centralNode->Size.y
      );
  }
}

void UserInterface::createSettingsWindow(VkRenderData& renderData, ModelInstanceCamData& modInstCamData) {
    ImGuiIO& io = ImGui::GetIO();
    ImGuiWindowFlags imguiWindowFlags = 0;

    ImGui::SetNextWindowBgAlpha(0.8f);

    /* dim background for modal dialogs */
    ImGuiStyle& style = ImGui::GetStyle();
    style.Colors[ImGuiCol_ModalWindowDimBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.75f);

    bool loadModelRequest = false;
    bool loadLevelRequest = false;
    bool loadSkyboxRequest = false;

    bool openUnsavedChangesNewDialog = false;
    bool openUnsavedChangesLoadDialog = false;
    bool openUnsavedChangesExitDialog = false;

    if (ImGui::BeginMainMenuBar()) {
        if (ImGui::BeginMenu("File")) {
            ImGui::MenuItem("New Config", "CTRL+N", &renderData.rdNewConfigRequest);
            ImGui::MenuItem("Load Config", "CTRL+L", &renderData.rdLoadConfigRequest);
            ImGui::BeginDisabled(modInstCamData.micModelList.size() == 1);
            ImGui::MenuItem("Save Config", "CTRL+S", &renderData.rdSaveConfigRequest);
            ImGui::EndDisabled();
            ImGui::MenuItem("Exit", "CTRL+Q", &renderData.rdRequestApplicationExit);
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu("Edit")) {
            ImGui::BeginDisabled(modInstCamData.micSettingsContainer->getUndoSize() == 0);
            if (ImGui::MenuItem("Undo", "CTRL+Z")) {
                modInstCamData.micUndoCallbackFunction();
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(modInstCamData.micSettingsContainer->getRedoSize() == 0);
            if (ImGui::MenuItem("Redo", "CTRL+Y")) {
                modInstCamData.micRedoCallbackFunction();
            }
            ImGui::EndDisabled();
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu("Models")) {
            ImGui::MenuItem("Load Model...", nullptr, &loadModelRequest);
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu("Levels")) {
            ImGui::MenuItem("Load Level...", nullptr, &loadLevelRequest);
            ImGui::MenuItem("Load Skybox...", nullptr, &loadSkyboxRequest);
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu("Collisions")) {
            if (ImGui::BeginMenu("Collision-Check")) {
                if (ImGui::RadioButton("None##CollCheck",
                    renderData.rdCheckCollisions == collisionChecks::none)) {
                    renderData.rdCheckCollisions = collisionChecks::none;
                }
                if (ImGui::RadioButton("2D Bounding Box##CollCheck",
                    renderData.rdCheckCollisions == collisionChecks::boundingBox)) {
                    renderData.rdCheckCollisions = collisionChecks::boundingBox;
                }
                if (ImGui::RadioButton("Bounding Spheres##CollCheck",
                    renderData.rdCheckCollisions == collisionChecks::boundingSpheres)) {
                    renderData.rdCheckCollisions = collisionChecks::boundingSpheres;
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("AABB")) {
                if (ImGui::RadioButton("None##AABB", renderData.rdDrawCollisionAABBs == collisionDebugDraw::none)) {
                    renderData.rdDrawCollisionAABBs = collisionDebugDraw::none;
                }
                if (ImGui::RadioButton("Colliding##AABB", renderData.rdDrawCollisionAABBs == collisionDebugDraw::colliding)) {
                    renderData.rdDrawCollisionAABBs = collisionDebugDraw::colliding;
                }
                if (ImGui::RadioButton("Selected##AABB", renderData.rdDrawCollisionAABBs == collisionDebugDraw::selected)) {
                    renderData.rdDrawCollisionAABBs = collisionDebugDraw::selected;
                }
                if (ImGui::RadioButton("All##AABB", renderData.rdDrawCollisionAABBs == collisionDebugDraw::all)) {
                    renderData.rdDrawCollisionAABBs = collisionDebugDraw::all;
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Bounding Sphere")) {
                if (ImGui::RadioButton("None##Sphere",
                    renderData.rdDrawBoundingSpheres == collisionDebugDraw::none)) {
                    renderData.rdDrawBoundingSpheres = collisionDebugDraw::none;
                }
                if (ImGui::RadioButton("Colliding##Sphere",
                    renderData.rdDrawBoundingSpheres == collisionDebugDraw::colliding)) {
                    renderData.rdDrawBoundingSpheres = collisionDebugDraw::colliding;
                }
                if (ImGui::RadioButton("Selected##Sphere",
                    renderData.rdDrawBoundingSpheres == collisionDebugDraw::selected)) {
                    renderData.rdDrawBoundingSpheres = collisionDebugDraw::selected;
                }
                if (ImGui::RadioButton("All##Sphere",
                    renderData.rdDrawBoundingSpheres == collisionDebugDraw::all)) {
                    renderData.rdDrawBoundingSpheres = collisionDebugDraw::all;
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Bounding Capsule")) {
                if (ImGui::RadioButton("None##Capsule",
                    renderData.rdDrawBoundingCapsules == collisionDebugDraw::none)) {
                    renderData.rdDrawBoundingCapsules = collisionDebugDraw::none;
                }
                if (ImGui::RadioButton("Selected##Capsule",
                    renderData.rdDrawBoundingCapsules == collisionDebugDraw::capsule)) {
                    renderData.rdDrawBoundingCapsules = collisionDebugDraw::capsule;
                }
                ImGui::EndMenu();
            }

            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu("Controls")) {
            ImGui::MenuItem("Controls...", nullptr, &mControlsWindowOpen);
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu("View")) {
            ImGui::MenuItem("Instance Positions", nullptr, &mInstancePosWindowOpen);
            ImGui::MenuItem("Status Bar", nullptr, &mStatusBarVisible);
            ImGui::MenuItem("Level Settings", nullptr, &mShowLevelSettings);
            ImGui::MenuItem("Show Loaded Levels", nullptr, &mLoadedLevels);
            ImGui::MenuItem("Show GameObjects", nullptr, &mShowGameObjects);
            ImGui::MenuItem("Draw Skybox", nullptr, &mDrawSkybox);
            ImGui::EndMenu();
        }

        if (!mControlsHelpText.empty()) {
            if (ImGui::BeginMenu("Help")) {
                ImGui::MenuItem("Show Controls", "F1", &renderData.rdShowControlsHelpRequest);
                ImGui::EndMenu();
            }
        }
        ImGui::EndMainMenuBar();
    }

    /* application exit */
    if (renderData.rdRequestApplicationExit) {
        ImGuiFileDialog::Instance()->Close();
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::OpenPopup("Do you want to quit?");
    }

    if (ImGui::BeginPopupModal("Do you want to quit?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("  Exit Application?  ");

        /* cheating a bit to get buttons more to the center */
        ImGui::Indent();
        if (ImGui::Button("OK") || ImGui::IsKeyPressed(ImGui::GetKeyIndex(ImGuiKey_Enter))) {
            if (modInstCamData.micGetConfigDirtyCallbackFunction()) {
                openUnsavedChangesExitDialog = true;
                renderData.rdRequestApplicationExit = false;
            }
            else {
                renderData.rdAppExitCallbackFunction();
            }
            ImGui::CloseCurrentPopup();
        }

        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGui::GetKeyIndex(ImGuiKey_Escape))) {
            renderData.rdRequestApplicationExit = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    /* unsaved changes, ask */
    if (openUnsavedChangesExitDialog) {
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::OpenPopup("Exit - Unsaved Changes");
    }

    if (ImGui::BeginPopupModal("Exit - Unsaved Changes", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("You have unsaved Changes!");
        ImGui::Text("Still exit?");

        /* cheating a bit to get buttons more to the center */
        ImGui::Indent();
        if (ImGui::Button("OK") || ImGui::IsKeyPressed(ImGui::GetKeyIndex(ImGuiKey_Enter))) {
            renderData.rdAppExitCallbackFunction();
            ImGui::CloseCurrentPopup();
        }

        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGui::GetKeyIndex(ImGuiKey_Escape))) {
            renderData.rdRequestApplicationExit = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    /* new config */
    if (renderData.rdNewConfigRequest) {
        if (modInstCamData.micGetConfigDirtyCallbackFunction()) {
            openUnsavedChangesNewDialog = true;
        }
        else {
            modInstCamData.micNewConfigCallbackFunction();
        }
    }

    /* unsaved changes, ask */
    if (openUnsavedChangesNewDialog) {
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::OpenPopup("New - Unsaved Changes");
    }

    if (ImGui::BeginPopupModal("New - Unsaved Changes", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("You have unsaved Changes!");
        ImGui::Text("Continue?");

        /* cheating a bit to get buttons more to the center */
        ImGui::Indent();
        if (ImGui::Button("OK") || ImGui::IsKeyPressed(ImGui::GetKeyIndex(ImGuiKey_Enter))) {
            modInstCamData.micNewConfigCallbackFunction();
            ImGui::CloseCurrentPopup();
        }

        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGui::GetKeyIndex(ImGuiKey_Escape))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    const std::string defaultFileName = "config/conf.acfg";

    /* load config */
    if (renderData.rdLoadConfigRequest) {
        IGFD::FileDialogConfig config;
        config.path = ".";
        config.countSelectionMax = 1;
        config.flags = ImGuiFileDialogFlags_Modal;
        config.filePathName = defaultFileName;
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGuiFileDialog::Instance()->OpenDialog("LoadConfigFile", "Load Configuration File",
            ".acfg", config);
    }

    bool loadSuccessful = true;
    if (ImGuiFileDialog::Instance()->Display("LoadConfigFile")) {
        if (ImGuiFileDialog::Instance()->IsOk()) {
            if (modInstCamData.micGetConfigDirtyCallbackFunction()) {
                openUnsavedChangesLoadDialog = true;
            }
            else {
                std::string filePathName = ImGuiFileDialog::Instance()->GetFilePathName();
                loadSuccessful = modInstCamData.micLoadConfigCallbackFunction(filePathName);
            }
        }
        ImGuiFileDialog::Instance()->Close();
    }

    /* ask for replacement  */
    if (openUnsavedChangesLoadDialog) {
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::OpenPopup("Load - Unsaved Changes");
    }

    if (ImGui::BeginPopupModal("Load - Unsaved Changes", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("You have unsaved Changes!");
        ImGui::Text("Continue?");

        /* cheating a bit to get buttons more to the center */
        ImGui::Indent();
        if (ImGui::Button("OK") || ImGui::IsKeyPressed(ImGui::GetKeyIndex(ImGuiKey_Enter))) {
            std::string filePathName = ImGuiFileDialog::Instance()->GetFilePathName();
            loadSuccessful = modInstCamData.micLoadConfigCallbackFunction(filePathName);
            ImGui::CloseCurrentPopup();
        }

        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGui::GetKeyIndex(ImGuiKey_Escape))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    /* show error message if load was not successful */
    if (!loadSuccessful) {
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::OpenPopup("Load Error!");
    }

    if (ImGui::BeginPopupModal("Load Error!", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Error loading config!");
        ImGui::Text("Check console output!");

        /* cheating a bit to get buttons more to the center */
        ImGui::Indent();
        ImGui::Indent();
        ImGui::Indent();
        if (ImGui::Button("OK") || ImGui::IsKeyPressed(ImGui::GetKeyIndex(ImGuiKey_Enter))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    /* save config */
    if (renderData.rdSaveConfigRequest) {
        IGFD::FileDialogConfig config;
        config.path = ".";
        config.countSelectionMax = 1;
        config.flags = ImGuiFileDialogFlags_Modal | ImGuiFileDialogFlags_ConfirmOverwrite;
        config.filePathName = defaultFileName;
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGuiFileDialog::Instance()->OpenDialog("SaveConfigFile", "Save Configuration File",
            ".acfg", config);
    }

    bool saveSuccessful = true;
    if (ImGuiFileDialog::Instance()->Display("SaveConfigFile")) {
        if (ImGuiFileDialog::Instance()->IsOk()) {
            std::string filePathName = ImGuiFileDialog::Instance()->GetFilePathName();
            saveSuccessful = modInstCamData.micSaveConfigCallbackFunction(filePathName);

            if (saveSuccessful) {
                modInstCamData.micSetConfigDirtyCallbackFunction(false);
            }
        }
        ImGuiFileDialog::Instance()->Close();
    }

    /* show error message if save was not successful */
    if (!saveSuccessful) {
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::OpenPopup("Save Error!");
    }

    if (ImGui::BeginPopupModal("Save Error!", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Error saving config!");
        ImGui::Text("Check console output!");

        /* cheating a bit to get buttons more to the center */
        ImGui::Indent();
        ImGui::Indent();
        ImGui::Indent();
        if (ImGui::Button("OK") || ImGui::IsKeyPressed(ImGui::GetKeyIndex(ImGuiKey_Enter))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    /* load model */
    if (loadModelRequest) {
        IGFD::FileDialogConfig config;
        config.path = ".";
        config.countSelectionMax = 1;
        config.flags = ImGuiFileDialogFlags_Modal;
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGuiFileDialog::Instance()->OpenDialog("ChooseModelFile", "Choose Model File",
            "Supported Model Files{.gltf,.glb,.obj,.fbx,.dae,.mdl,.md3,.pk3}", config);
    }

    if (ImGuiFileDialog::Instance()->Display("ChooseModelFile")) {
        if (ImGuiFileDialog::Instance()->IsOk()) {

            std::string filePathName = ImGuiFileDialog::Instance()->GetFilePathName();

            /* try to construct a relative path */
            std::filesystem::path currentPath = std::filesystem::current_path();
            std::string relativePath = std::filesystem::relative(filePathName, currentPath).generic_string();

            if (!relativePath.empty()) {
                filePathName = relativePath;
            }
            /* Windows does understand forward slashes, but std::filesystem preferres backslashes... */
            std::replace(filePathName.begin(), filePathName.end(), '\\', '/');

            if (!modInstCamData.micModelAddCallbackFunction(filePathName, true, true)) {
                Logger::log(1, "%s error: unable to load model file '%s', unnown error \n", __FUNCTION__, filePathName.c_str());
            }
        }
        ImGuiFileDialog::Instance()->Close();
    }

    /* load level */
    if (loadLevelRequest) {
        IGFD::FileDialogConfig config;
        config.path = "./projects/demo/Assets/Levels";
        config.countSelectionMax = 1;
        config.flags = ImGuiFileDialogFlags_Modal;
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGuiFileDialog::Instance()->OpenDialog("ChooseLevelFile", "Choose Level File",
            "Supported Level Files{.gltf,.glb,.obj,.fbx,.dae,.pk3}", config);
    }

    if (ImGuiFileDialog::Instance()->Display("ChooseLevelFile")) {
        if (ImGuiFileDialog::Instance()->IsOk()) {

            std::string filePathName = ImGuiFileDialog::Instance()->GetFilePathName();

            /* try to construct a relative path */
            std::filesystem::path currentPath = std::filesystem::current_path();
            std::string relativePath = std::filesystem::relative(filePathName, currentPath).generic_string();

            if (!relativePath.empty()) {
                filePathName = relativePath;
            }
            /* Windows does understand forward slashes, but std::filesystem preferres backslashes... */
            std::replace(filePathName.begin(), filePathName.end(), '\\', '/');

            if (!modInstCamData.micLevelAddCallbackFunction(filePathName)) {
                Logger::log(1, "%s error: unable to load level file '%s', unnown error \n", __FUNCTION__, filePathName.c_str());
            }
            else {
                Level level;
                level.fileType = FileType::LEVEL;
                level.level = modInstCamData.micLevels.at(modInstCamData.micSelectedLevel);
                level.name = currentPath.filename().string();
                levelHierarchy.addLevel(level);
            }
        }
        ImGuiFileDialog::Instance()->Close();
    }

    if (loadSkyboxRequest) {
        IGFD::FileDialogConfig config;
        config.path = "./projects/demo/Assets/Textures/Skybox";
        config.countSelectionMax = 1;
        config.flags = ImGuiFileDialogFlags_Modal;
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGuiFileDialog::Instance()->OpenDialog("ChooseSkyboxFile", "Choose Skybox File",
            "Supported Level Files{.png,.jpg,.jpeg,.tga}", config);
    }

    if (ImGuiFileDialog::Instance()->Display("ChooseSkyboxFile")) {
        if (ImGuiFileDialog::Instance()->IsOk()) {

            std::string filePathName = ImGuiFileDialog::Instance()->GetFilePathName();

            /* try to construct a relative path */
            std::filesystem::path currentPath = std::filesystem::current_path();
            std::string relativePath = std::filesystem::relative(filePathName, currentPath).generic_string();

            if (!relativePath.empty()) {
                filePathName = relativePath;
            }
            /* Windows does understand forward slashes, but std::filesystem preferres backslashes... */
            std::replace(filePathName.begin(), filePathName.end(), '\\', '/');

            if (!Texture::loadCubemapTexture(renderData, *skyboxTexture, filePathName, false)) {
                mSkyboxValid = false;
                Logger::log(1, "%s error: could not load skybox texture '%s'\n", __FUNCTION__, filePathName.c_str());
            }
            else {
                mSkyboxValid = true;
                mDrawSkybox = true;
            }
        }
        ImGuiFileDialog::Instance()->Close();
    }

    /* show help text */
    if (renderData.rdShowControlsHelpRequest && !mControlsHelpText.empty()) {
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::OpenPopup("Controls");
    }

    bool helpWindowOpen = true;
    if (ImGui::BeginPopupModal("Controls", &helpWindowOpen, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped("%s", mControlsHelpText.c_str());
        ImGui::EndPopup();
    }

    if (mControlsWindowOpen) {     
        ImGui::Begin("Control Settings", &mControlsWindowOpen, 0);
        static KeyBindings editableBindings = gControls.getKeyBindings();

        auto showRebindButton = [&](const char* label, int* keyPtr) {
            std::string buttonLabel = std::string(label) + ": " + gControls.getKeyDisplayName(*keyPtr);
            if (ImGui::Button(buttonLabel.c_str(), ImVec2(500, 30))) {
                rebindContext.awaitingKey = true;
                rebindContext.actionName = label;
                rebindContext.targetKey = keyPtr;
            }
            };

        if (rebindContext.awaitingKey) {
            mControlsSetting = true;
            settingKeyName = rebindContext.actionName.c_str();
        }
        else {
            mControlsSetting = false;
        }
        ImGui::Text("\nMove Camera:");   
        showRebindButton("Move Up", &editableBindings.cameraUp);
        showRebindButton("Move Down", &editableBindings.cameraDown);
        showRebindButton("Move Left", &editableBindings.cameraLeft);
        showRebindButton("Move Right", &editableBindings.cameraRight);
        showRebindButton("Move Forward", &editableBindings.cameraForward);
        showRebindButton("Move Backward", &editableBindings.cameraBackward);
        ImGui::Text("Change MoveState:");
        showRebindButton("Move Up", &editableBindings.up);
        showRebindButton("Move Down", &editableBindings.down);
        showRebindButton("Move Left", &editableBindings.left);
        showRebindButton("Move Right", &editableBindings.right);
        showRebindButton("Move Forward", &editableBindings.forward);
        showRebindButton("Move Backward", &editableBindings.backward);
        ImGui::Text("Do Action");
        showRebindButton("Activate / Fire:", &editableBindings.action);
        ImGui::Text("Game Engine Settings:");
        showRebindButton("change ApplicationMode", &editableBindings.applicationMode);
        showRebindButton("select AppModeEdit", &editableBindings.appModeEdit);
        showRebindButton("select AppModePlay", &editableBindings.appModePlay);
        showRebindButton("select AppModeView", &editableBindings.appModeView);
        showRebindButton("Toggle FullscreenMode", &editableBindings.toggleFullscreen);
        showRebindButton("show ControlsHelp", &editableBindings.showControlsHelpRequest);
        showRebindButton("select InstanceEditModeMove", &editableBindings.instanceEditModeMove);
        showRebindButton("select InstanceEditModeRotate", &editableBindings.instanceEditModeRotate);
        showRebindButton("select InstanceEditModeScale", &editableBindings.instanceEditModeScale);
        showRebindButton("Undo Last Operation", &editableBindings.undoLastOperation);
        showRebindButton("Redo Last Operation", &editableBindings.redoLastOperation);
        showRebindButton("New Config", &editableBindings.newConfigRequest);
        showRebindButton("Load Config", &editableBindings.loadConfigRequest);
        showRebindButton("Save Config", &editableBindings.saveConfigRequest);
        showRebindButton("Exit Application", &editableBindings.exitApplication);
        showRebindButton("Instance Move Y Axis (When Mouse Is Moved (1))", &editableBindings.instanceMoveYAxisWhenMouseIsMoved_1);
        showRebindButton("Instance Move Y Axis (When Mouse Is Moved (2))", &editableBindings.instanceMoveYAxisWhenMouseIsMoved_2);
        showRebindButton("Select Previous Camera", &editableBindings.prevSelectedCamera);
        showRebindButton("Select Next Camera", &editableBindings.nextSelectedCamera);
        showRebindButton("Zoom Up Movement (With Mousewheel)", &editableBindings.zoomUpMovement);
        showRebindButton("Speed Up Movement (When Camera Moves (1))", &editableBindings.speedUpMovement_1);
        showRebindButton("Speed Up Movement (When Camera Moves (2))", &editableBindings.speedUpMovement_2);
        showRebindButton("Next MoveState: Roll", &editableBindings.moveStateRoll);
        showRebindButton("Next MoveState: Punch", &editableBindings.moveStatePunch);
        showRebindButton("Next MoveState: Kick", &editableBindings.moveStateKick);
        showRebindButton("Next MoveState: Wave", &editableBindings.moveStateWave);
        showRebindButton("Next MoveState: Interact", &editableBindings.moveStateInteract);
        showRebindButton("Next MoveState: Pick", &editableBindings.moveStatePick);
        showRebindButton("Next MoveState: Jump Or Hop", &editableBindings.moveStateJumpOrHop);
        ImGui::Text("Apply & Save Settings:");
        if (ImGui::Button("Apply & Save Settings", ImVec2(250, 50))) {
            gControls.setKeyBindings(editableBindings);
            gControls.saveBindings();
        }

        ImGui::End();
    }

    /* reset values to false to avoid side-effects */
    renderData.rdNewConfigRequest = false;
    renderData.rdLoadConfigRequest = false;
    renderData.rdSaveConfigRequest = false;
    renderData.rdShowControlsHelpRequest = false;

    if (mLoadedLevels && !mHideEditor) {
        levelHierarchy.createFrame();
    }

    if (mShowGameObjects && !mHideEditor) {
        gameObjectHierarchy.createFrame();
    }

    if (mShowLevelSettings && !mHideEditor) {
        createFrameLevel(renderData, modInstCamData);
    }

    if (mDrawSkybox && mSkyboxValid) {
        renderData.rdDrawSkybox = true;
    }
    else {
        renderData.rdDrawSkybox = false;
    }
}

void UserInterface::hideMouse(bool hide) {
  /* v1.89.8 removed the check for disabled mouse cursor in GLFW
   * we need to ignore the mouse postion if the mouse lock is active */
  ImGuiIO& io = ImGui::GetIO();

  if (hide) {
    io.ConfigFlags |= ImGuiConfigFlags_NoMouse;
  } else {
    io.ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
  }
}

void UserInterface::createStatusBar(VkRenderData& renderData, ModelInstanceCamData& modInstCamData) {
    if (!mStatusBarVisible || mHideEditor) {
        return;
    }

    const ImGuiWindowFlags statusBarFlags =
        ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoScrollbar |
        ImGuiWindowFlags_NoResize;

    // Ausgewählte Instanz prüfen.
    const int instanceIndex = modInstCamData.micSelectedInstance;
    const auto& instances = modInstCamData.micAssimpInstances;

    if (instanceIndex >= 0 && static_cast<std::size_t>(instanceIndex) < instances.size()) {

        inspectorWindow.mCurrentInstance = instances.at(instanceIndex);
    }
    else {
        // Keine veraltete Instanzreferenz behalten.
        inspectorWindow.mCurrentInstance.reset();
    }

    ImGui::SetNextWindowPos(ImVec2(0.0f, renderData.rdHeight - 35.0f), ImGuiCond_Always);

    ImGui::SetNextWindowSize(ImVec2(renderData.rdWidth, 35.0f));

    ImGui::SetNextWindowBgAlpha(0.5f);

    if (ImGui::Begin("Status", nullptr, statusBarFlags)) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Mode (F10):");
        ImGui::SameLine();

        if (ImGui::Button(renderData.mAppModeMap.at(renderData.rdApplicationMode).c_str())) {
            if (modInstCamData.micSsetAppModeCallbackFunction) {
                modInstCamData.micSsetAppModeCallbackFunction(++renderData.rdApplicationMode);
            }
        }

        // Auch die ausgewählte Kamera prüfen.
        const int cameraIndex = modInstCamData.micSelectedCamera;
        const auto& cameras = modInstCamData.micCameras;

        const char* cameraName = "Keine";

        if (cameraIndex >= 0 && static_cast<std::size_t>(cameraIndex) < cameras.size() && cameras.at(cameraIndex)) {
            cameraName = cameras.at(cameraIndex)->getName().c_str();

            ImGui::SameLine();
            ImGui::Text(" | Active Camera: %16s | FPS: %7.2f", cameraName, inspectorWindow.mFramesPerSecond);
        }
        else {
            ImGui::SameLine();
            ImGui::Text(" | Active Camera: %16s | FPS: %7.2f", cameraName, inspectorWindow.mFramesPerSecond);
        }

        ImGui::SameLine();

        if (inspectorWindow.mCurrentInstance) {
            const InstanceSettings settings = inspectorWindow.mCurrentInstance->getInstanceSettings();

            ImGui::Text(" | Speed: %2.4f | Accel: %2.4f | State: %6s", glm::length(settings.isSpeed), 
                glm::length(settings.isAccel), modInstCamData.micMoveStateMap.at(settings.isMoveState).c_str()
            );
        }
        else {
            ImGui::TextUnformatted(" | Keine Instanz ausgewaehlt");
        }
    }

    ImGui::End();
}

void UserInterface::createPositionsWindow(VkRenderData& renderData, ModelInstanceCamData& modInstCamData) {
    std::shared_ptr<BoundingBox3D> worldBoundaries = modInstCamData.micWorldGetBoundariesCallbackFunction();
    /* window closed */
    if (!mInstancePosWindowOpen) {
        return;
    }

    ImGuiWindowFlags posWinFlags = 0;
    ImGui::SetNextWindowBgAlpha(0.5f);

    if (!ImGui::Begin("Instance Positions", &mInstancePosWindowOpen, posWinFlags)) {
        /* window collapsed */
        ImGui::End();
        return;
    }

    if (ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows)) {
        /* zoom in/out with mouse wheel */
        ImGuiIO& io = ImGui::GetIO();
        mOctreeZoomFactor += 0.025f * io.MouseWheel;
        mOctreeZoomFactor = std::clamp(mOctreeZoomFactor, 0.1f, 5.0f);

        /* rotate octree view when right mouse button is pressed */
        if (ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
            mOctreeRotation.y += io.MouseDelta.x;
            mOctreeRotation.x += io.MouseDelta.y;
        }

        /* move octree view when middle mouse button is pressed */
        if (ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
            mOctreeTranslation.x += io.MouseDelta.x;
            mOctreeTranslation.y += io.MouseDelta.y;
        }
    }

    glm::vec4 red = glm::vec4(1.0f, 0.0f, 0.0f, 1.0f);
    glm::vec4 yellow = glm::vec4(1.0f, 1.0f, 0.0f, 1.0f);
    glm::vec4 green = glm::vec4(0.0f, 1.0f, 0.0f, 1.0f);
    glm::vec4 white = glm::vec4(1.0f, 1.0f, 1.0f, 1.0f);

    mOctreeLines.vertices.clear();
    /* draw octree boxes first */
    const std::vector<BoundingBox3D> treeBoxes = modInstCamData.micOctreeGetBoxesCallbackFunction();
    for (const auto& box : treeBoxes) {
        AABB boxAABB{};
        boxAABB.create(box.getFrontTopLeft());
        boxAABB.addPoint(box.getFrontTopLeft() + box.getSize());

        std::shared_ptr<VkLineMesh> instanceLines = boxAABB.getAABBLines(white);
        mOctreeLines.vertices.insert(mOctreeLines.vertices.end(), instanceLines->vertices.begin(), instanceLines->vertices.end());
    }

    /* draw instance AABBs second */
    for (const auto& instance : modInstCamData.micAssimpInstances) {
        InstanceSettings instSettings = instance->getInstanceSettings();
        int instanceId = instSettings.isInstanceIndexPosition;
        /* skip null instance */
        if (instanceId == 0) {
            continue;
        }

        AABB instanceAABB = instance->getModel()->getAABB(instSettings);

        const auto iter = std::find_if(modInstCamData.micInstanceCollisions.begin(), modInstCamData.micInstanceCollisions.end(),
            [instanceId](std::pair<int, int> values) {
                return instanceId == values.first || instanceId == values.second;
            });

        std::shared_ptr<VkLineMesh> instanceLines = nullptr;
        if (iter != modInstCamData.micInstanceCollisions.end()) {
            /* colliding instances in red */
            instanceLines = instanceAABB.getAABBLines(red);
        }
        else {
            /* all other instances in yellow */
            instanceLines = instanceAABB.getAABBLines(yellow);
        }
        mOctreeLines.vertices.insert(mOctreeLines.vertices.end(), instanceLines->vertices.begin(), instanceLines->vertices.end());

        /* draw a green box around the selected instance */
        if (modInstCamData.micSelectedInstance == instanceId) {
            instanceAABB.setMinPos(instanceAABB.getMinPos() - glm::vec3(1.0f));
            instanceAABB.setMaxPos(instanceAABB.getMaxPos() + glm::vec3(1.0f));
            instanceLines = instanceAABB.getAABBLines(green);
        }
        mOctreeLines.vertices.insert(mOctreeLines.vertices.end(), instanceLines->vertices.begin(), instanceLines->vertices.end());
    }

    ImDrawList* drawList = ImGui::GetWindowDrawList();

    ImVec2 cursorPos = ImGui::GetCursorScreenPos();
    ImVec2 windowSize = ImGui::GetWindowSize();

    ImVec2 drawArea = ImVec2(cursorPos.x + windowSize.x - 16.0f, cursorPos.y + windowSize.y - 32.0f);
    ImVec2 drawAreaCenter = ImVec2(cursorPos.x + windowSize.x / 2.0f - 8.0f, cursorPos.y + windowSize.y / 2.0f - 16.0f);

    drawList->AddRect(cursorPos, drawArea, IM_COL32(255, 255, 255, 192));
    drawList->AddRectFilled(cursorPos, drawArea, IM_COL32(64, 64, 64, 128));
    drawList->PushClipRect(cursorPos, drawArea, true);

    mScaleMat = glm::scale(glm::mat4(1.0f), glm::vec3(mOctreeZoomFactor));
    mRotationMat = glm::rotate(mScaleMat, glm::radians(mOctreeRotation.x), glm::vec3(1.0f, 0.0f, 0.0f));
    mOctreeViewMat = glm::rotate(mRotationMat, glm::radians(mOctreeRotation.y), glm::vec3(0.0f, 1.0f, 0.0f));

    for (int i = 0; i < mOctreeLines.vertices.size(); i += 2) {
        VkLineVertex startVert = mOctreeLines.vertices.at(i);
        VkLineVertex endVert = mOctreeLines.vertices.at(i + 1);

        glm::vec3 startPos = mOctreeViewMat * startVert.position;
        glm::vec3 endPos = mOctreeViewMat * endVert.position;

        ImVec2 pointStart = ImVec2(drawAreaCenter.x + startPos.x + mOctreeTranslation.x,
            drawAreaCenter.y + startPos.z + mOctreeTranslation.y);
        ImVec2 pointEnd = ImVec2(drawAreaCenter.x + endPos.x + mOctreeTranslation.x,
            drawAreaCenter.y + endPos.z + mOctreeTranslation.y);

        drawList->AddLine(pointStart, pointEnd,
            ImColor(startVert.color.r, startVert.color.g, startVert.color.b, 0.6f));
    }

    if (renderData.rdDrawLevelWireframeMiniMap) {
        for (int i = 0; i < renderData.rdLevelWireframeMiniMapMesh->vertices.size(); i += 2) {
            VkLineVertex startVert = renderData.rdLevelWireframeMiniMapMesh->vertices.at(i);
            VkLineVertex endVert = renderData.rdLevelWireframeMiniMapMesh->vertices.at(i + 1);

            glm::vec3 startPos = mOctreeViewMat * startVert.position;
            glm::vec3 endPos = mOctreeViewMat * endVert.position;

            ImVec2 pointStart = ImVec2(drawAreaCenter.x + startPos.x + mOctreeTranslation.x,
                drawAreaCenter.y + startPos.z + mOctreeTranslation.y);
            ImVec2 pointEnd = ImVec2(drawAreaCenter.x + endPos.x + mOctreeTranslation.x,
                drawAreaCenter.y + endPos.z + mOctreeTranslation.y);

            drawList->AddLine(pointStart, pointEnd,
                ImColor(startVert.color.r, startVert.color.g, startVert.color.b, 0.1f));
        }
    }

    drawList->PopClipRect();

    ImGui::End();
}

void UserInterface::createFrameLevel(VkRenderData& renderData, ModelInstanceCamData& modInstCamData) {
    ImGuiIO& io = ImGui::GetIO();
    ImGuiWindowFlags imguiWindowFlags = 0;

    /* clamp manual input on all sliders to min/max */
    ImGuiSliderFlags flags = ImGuiSliderFlags_AlwaysClamp;

    if (ImGui::Begin("Level Settings", &mShowLevelSettings, imguiWindowFlags)) {
        /* state is changed during model deletion, so save it first */
        bool levelListEmtpy = modInstCamData.micLevels.size() == 1;
        bool nullLevelSelected = modInstCamData.micSelectedLevel == 0;
        std::string selectedLevelName = "None";

        LevelSettings settings;

        if (levelHierarchy.selectedIndex != -1) {
            if (!nullLevelSelected) {
                if (mCurrentLevel != modInstCamData.micLevels.at(modInstCamData.micSelectedLevel)) {
                    mCurrentLevel = modInstCamData.micLevels.at(modInstCamData.micSelectedLevel);
                }
                settings = mCurrentLevel->getLevelSettings();
                selectedLevelName = levelHierarchy.levels.at(levelHierarchy.selectedIndex).name;
            }

            ImGui::BeginDisabled(levelListEmtpy);

            /* map with loaded levels */
            ImGui::AlignTextToFramePadding();
            ImGui::Text("Level: %s", levelHierarchy.levels.at(levelHierarchy.selectedIndex).name.c_str());

            /* level settings, like instance */
            bool recreateLevelData = false;
            ImGui::AlignTextToFramePadding();
            ImGui::Text("Swap Y/Z axes:     ");
            ImGui::SameLine();
            if (ImGui::Checkbox("##LevelAxisSwap", &settings.lsSwapYZAxis)) {
                recreateLevelData = true;
            }

            ImGui::AlignTextToFramePadding();
            ImGui::Text("Pos (X/Y/Z):       ");
            ImGui::SameLine();
            ImGui::SliderFloat3("##LevelPos", glm::value_ptr(settings.lsWorldPosition),
                -150.0f, 150.0f, "%.3f", flags);
            if (ImGui::IsItemDeactivatedAfterEdit() || ImGui::IsItemActive()) {
                recreateLevelData = true;
            }

            ImGui::AlignTextToFramePadding();
            ImGui::Text("Rotation (X/Y/Z):  ");
            ImGui::SameLine();
            ImGui::SliderFloat3("##LevelRot", glm::value_ptr(settings.lsWorldRotation),
                -180.0f, 180.0f, "%.3f", flags);
            if (ImGui::IsItemDeactivatedAfterEdit() || ImGui::IsItemActive()) {
                recreateLevelData = true;
            }

            ImGui::AlignTextToFramePadding();
            ImGui::Text("Scale:             ");
            ImGui::SameLine();
            ImGui::SliderFloat("##LevelScale", &settings.lsScale,
                0.001f, 10.0f, "%.4f", flags);
            if (ImGui::IsItemDeactivatedAfterEdit() || ImGui::IsItemActive()) {
                recreateLevelData = true;
            }

            ImGui::Text("                   ");
            ImGui::SameLine();
            if (ImGui::Button("Reset Values to Zero##Level")) {
                LevelSettings defaultSettings{};
                std::string levelFileName = settings.lsLevelFilename;
                std::string levelFileNamePath = settings.lsLevelFilenamePath;

                settings = defaultSettings;
                settings.lsLevelFilename = levelFileName;
                settings.lsLevelFilenamePath = levelFileNamePath;

                recreateLevelData = true;
            }

            ImGui::AlignTextToFramePadding();
            ImGui::Text("Colliding Tris:    %10i", renderData.rdNumberOfCollidingTriangles);
            ImGui::AlignTextToFramePadding();
            ImGui::Text("Ground Tris:       %10i", renderData.rdNumberOfCollidingGroundTriangles);

            ImGui::AlignTextToFramePadding();
            ImGui::Text("Max Ground Slope:  ");
            ImGui::SameLine();
            ImGui::SliderFloat("##MaxSlope", &renderData.rdMaxLevelGroundSlopeAngle,
                0.0f, 45.0f, "%.2f", flags);
            if (ImGui::IsItemDeactivatedAfterEdit() || ImGui::IsItemActive()) {
                recreateLevelData = true;
            }

            ImGui::AlignTextToFramePadding();
            ImGui::Text("Max Stair Height:  ");
            ImGui::SameLine();
            ImGui::SliderFloat("##MaxStairHeight", &renderData.rdMaxStairstepHeight,
                0.1f, 3.0f, "%.2f", flags);
            if (ImGui::IsItemDeactivatedAfterEdit() || ImGui::IsItemActive()) {
                recreateLevelData = true;
            }

            ImGui::AlignTextToFramePadding();
            ImGui::Text("Simple Gravity:    ");
            ImGui::SameLine();
            ImGui::Checkbox("##EnableGravity", &renderData.rdEnableSimpleGravity);

            ImGui::AlignTextToFramePadding();
            ImGui::Text("Draw AABB:         ");
            ImGui::SameLine();
            ImGui::Checkbox("##DrawLevelAABB", &renderData.rdDrawLevelAABB);

            ImGui::AlignTextToFramePadding();
            ImGui::Text("Draw Wireframe:    ");
            ImGui::SameLine();
            ImGui::Checkbox("##DrawLevelWireframe", &renderData.rdDrawLevelWireframe);

            ImGui::AlignTextToFramePadding();
            ImGui::Text("Draw Wire Map:     ");
            ImGui::SameLine();
            ImGui::Checkbox("##DrawLevelWireframeMiniMap", &renderData.rdDrawLevelWireframeMiniMap);

            ImGui::AlignTextToFramePadding();
            ImGui::Text("Draw Octree:       ");
            ImGui::SameLine();
            ImGui::Checkbox("##DrawLevelOctree", &renderData.rdDrawLevelOctree);

            ImGui::AlignTextToFramePadding();
            ImGui::Text("Octree Max Depth:  ");
            ImGui::SameLine();
            ImGui::SliderInt("##LevelOctreeMaxDepth", &renderData.rdLevelOctreeMaxDepth, 1, 10, "%d", flags);
            if (ImGui::IsItemDeactivatedAfterEdit() || ImGui::IsItemActive()) {
                recreateLevelData = true;
            }

            ImGui::AlignTextToFramePadding();
            ImGui::Text("Octree Threshold:  ");
            ImGui::SameLine();
            ImGui::SliderInt("##LevelOctreeThreshold", &renderData.rdLevelOctreeThreshold, 1, 20, "%d", flags);
            if (ImGui::IsItemDeactivatedAfterEdit() || ImGui::IsItemActive()) {
                recreateLevelData = true;
            }

            ImGui::AlignTextToFramePadding();
            ImGui::Text("Draw Ground Tris:  ");
            ImGui::SameLine();
            ImGui::Checkbox("##DrawGroundTriangles", &renderData.rdDrawGroundTriangles);

            ImGui::AlignTextToFramePadding();
            ImGui::Text("Draw Collisions:   ");
            ImGui::SameLine();
            ImGui::Checkbox("##DrawLevelCollidingTriangles", &renderData.rdDrawLevelCollisionTriangles);

            ImGui::AlignTextToFramePadding();
            ImGui::Text("Draw Neighbor Tris:");
            ImGui::SameLine();
            ImGui::Checkbox("##DrawGroundNeihgbors", &renderData.rdDrawNeighborTriangles);

            ImGui::AlignTextToFramePadding();
            ImGui::Text("Draw Instance Path:");
            ImGui::SameLine();
            ImGui::Checkbox("##DrawInstancePaths", &renderData.rdDrawInstancePaths);

            if (!nullLevelSelected) {
                modInstCamData.micLevels.at(modInstCamData.micSelectedLevel)->setLevelSettings(settings);
                if (recreateLevelData) {
                    modInstCamData.micLevelGenerateLevelDataCallbackFunction();
                }
            }

            ImGui::EndDisabled();
        }
        else {
            ImGui::Text("No Level Selected");
        }
    }

    ImGui::End();
}

void UserInterface::resetPositionWindowOctreeView() {
    mOctreeZoomFactor = 0.5f;
    mOctreeRotation = glm::vec3(-65.0f, 55.0f, 0.0f);
    mOctreeTranslation = glm::vec3(0.0f);
}

void UserInterface::render(VkRenderData& renderData) {
    // Falls die Steuerung verändert wird, erscheint dieses Fenster
    if (mControlsSetting) {
        ImGui::SetNextWindowPos(thinkingWindowPos);
        ImGui::SetNextWindowSize(ImVec2(250, 100));
        ImGui::Begin("Steuerung:");
        ImGui::Text("Taste fuer Funktion:\n");
        ImGui::Text("'%s'", settingKeyName);
        ImGui::Text("eingeben");
        ImGui::End();
    }
    
    ImGui::Render();
    ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), renderData.rdImGuiCommandBuffer);
}

void UserInterface::cleanup(VkRenderData& renderData) {
  ImGui_ImplVulkan_Shutdown();
  ImGui_ImplGlfw_Shutdown();

  ImNodes::DestroyContext();
  vkDestroyDescriptorPool(renderData.rdVkbDevice.device, renderData.rdImguiDescriptorPool, nullptr);
  ImGui::DestroyContext();
}
