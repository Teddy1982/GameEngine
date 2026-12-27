#include "../editor/GameUIEditor.h"
#include <algorithm>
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
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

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
#include "../scripting/ProjectScripts.h"
#include "../editor/ScriptComponentEdits.h"
#include "../tools/PrefabAssets.h"
#include "../editor/user_interface_globals.h"

#include "imgui_internal.h"

namespace {
void drawScriptBuildConsole(scripting::ProjectScripts& project, bool* open) {
    static ImGuiTextFilter filter;
    static bool info = true, warnings = true, errors = true;
    if (ImGui::Begin("Script Build Console", open)) {
        ImGui::Text("%s", scripting::BuildStateName(project.State()));
        ImGui::TextWrapped("%s", project.BuildStatus().c_str());
        if (ImGui::Button("Open build.log")) project.OpenBuildLog();
        ImGui::SameLine();
        filter.Draw("Filter");
        ImGui::Checkbox("Info", &info); ImGui::SameLine();
        ImGui::Checkbox("Warnings", &warnings); ImGui::SameLine();
        ImGui::Checkbox("Errors", &errors);
        if (ImGui::BeginChild("Build messages")) {
            for (const auto& entry : project.Messages()) {
                using scripting::BuildSeverity;
                if ((entry.severity == BuildSeverity::Info && !info) ||
                    (entry.severity == BuildSeverity::Warning && !warnings) ||
                    (entry.severity == BuildSeverity::Error && !errors) || !filter.PassFilter(entry.text.c_str())) continue;
                const bool location = !entry.file.empty() && entry.line > 0;
                if (entry.severity != BuildSeverity::Info) ImGui::PushStyleColor(ImGuiCol_Text,
                    entry.severity == BuildSeverity::Error ? ImVec4(1, .45f, .4f, 1) : ImVec4(1, .8f, .35f, 1));
                // Diagnostic text is display-only, not an ImGui ID or format string.
                ImGui::TextUnformatted(entry.text.c_str());
                if (location && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                    project.OpenVisualStudio(entry.file, entry.line);
                if (entry.severity != BuildSeverity::Info) ImGui::PopStyleColor();
            }
        }
        ImGui::EndChild();
    }
    ImGui::End();
}

void drawCreateScriptPopup(scripting::ProjectScripts& project, bool open) {
    static std::string scriptName;
    static bool openAfterCreate = true;
    if (open) {
        scriptName.clear();
        ImGui::OpenPopup("Create C++ Script");
    }
    if (!ImGui::BeginPopupModal("Create C++ Script", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::Text("Project: %s / Assets/Scripts", project.Name().c_str());
    ImGui::InputText("Script name", &scriptName);
    ImGui::Checkbox("Open in Visual Studio", &openAfterCreate);
    ImGui::BeginDisabled(!scripting::IsValidName(scriptName));
    if (ImGui::Button("Create") && project.Create(scriptName)) {
        if (openAfterCreate) project.OpenVisualStudio(project.SourceDirectory() / (scriptName + ".cpp"));
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
    ImGui::TextWrapped("%s", project.Status().c_str());
    ImGui::EndPopup();
}
} // namespace

bool UserInterface::init(VkRenderData& renderData, ModelInstanceCamData& modInstCamData) {
  this->renderData = &renderData;
  this->modInstCamData = &modInstCamData;
    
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

  VkResult result = vkCreateDescriptorPool(this->renderData->rdVkbDevice.device, &imguiPoolInfo, nullptr, &this->renderData->rdImguiDescriptorPool);
  if (result != VK_SUCCESS) {
    Logger::log(1, "%s error: could not init ImGui descriptor pool \n", __FUNCTION__);
    return false;
  }

  if (!ImGui_ImplGlfw_InitForVulkan(this->renderData->rdWindow, true)) {
    Logger::log(1, "%s error: could not init ImGui GLFW for Vulkan \n", __FUNCTION__);
    return false;
  }

  ImGui_ImplVulkan_InitInfo imguiIinitInfo{};
  imguiIinitInfo.Instance = this->renderData->rdVkbInstance.instance;
  imguiIinitInfo.PhysicalDevice = this->renderData->rdVkbPhysicalDevice.physical_device;
  imguiIinitInfo.Device = this->renderData->rdVkbDevice.device;
  imguiIinitInfo.Queue = this->renderData->rdGraphicsQueue;
  imguiIinitInfo.DescriptorPool = this->renderData->rdImguiDescriptorPool;
  imguiIinitInfo.MinImageCount = 2;
  imguiIinitInfo.ImageCount = static_cast<uint32_t>(this->renderData->rdSwapchainImages.size());
  imguiIinitInfo.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
  //  imguiIinitInfo.RenderPass = renderData->rdImGuiRenderpass;

  //=======================================================================================================
   //=======================================================================================================

  if (!ImGui_ImplVulkan_Init(&imguiIinitInfo, this->renderData->rdImGuiRenderpass)) {
      Logger::log(1, "%s error: could not init ImGui for Vulkan \n", __FUNCTION__);
      return false;
  }

  ImGuiIO& io1 = ImGui::GetIO();
  if (io1.Fonts->Fonts.empty()) {
      io1.Fonts->AddFontDefault();
  }

  {
      VkCommandPool uploadPool = this->renderData->rdCommandPool;
      VkCommandBuffer cmd = CommandBuffer::createSingleShotBuffer(renderData, uploadPool);
      if (cmd == VK_NULL_HANDLE) {
          Logger::log(1, "%s error: could not create single shot cmd buffer for ImGui font upload\n", __FUNCTION__);
          return false;
      }

      ImGui_ImplVulkan_CreateFontsTexture(cmd);

      if (!CommandBuffer::submitSingleShotBuffer(renderData, uploadPool, cmd, this->renderData->rdGraphicsQueue)) {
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

void UserInterface::createFrame() {
  ImGui_ImplVulkan_NewFrame();
  ImGui_ImplGlfw_NewFrame();
  ImGui::NewFrame();

  
 mSceneDockspace = ImGui::DockSpaceOverViewport(
      ImGui::GetMainViewport(),
      ImGuiDockNodeFlags_NoDockingInCentralNode |
      ImGuiDockNodeFlags_PassthruCentralNode
  );
  
  if (!mHideEditor) {
      inspectorWindow.createFrame();
      projectWindow.createFrame(renderData->rdApplicationMode == appMode::edit);
      createPositionsWindow();
  }

  if (ImGuiDockNode* centralNode =
      ImGui::DockBuilderGetCentralNode(mSceneDockspace)) {

      const ImVec2 mainPos = ImGui::GetMainViewport()->Pos;

      // Position relativ zum Hauptfenster.
      renderData->rdSceneViewportPos = glm::vec2(
          centralNode->Pos.x - mainPos.x,
          centralNode->Pos.y - mainPos.y
      );

      renderData->rdSceneViewportSize = glm::vec2(
          centralNode->Size.x,
          centralNode->Size.y
      );
  }
}

void UserInterface::drawPrefabViewportDrop(const glm::mat4& projectionView, glm::vec2 origin, glm::vec2 size) {
    const auto* project = modInstCamData ? modInstCamData->micProjectScripts : nullptr;
    const auto* payload = ImGui::GetDragDropPayload();
    if (mHideEditor || !project || !modInstCamData->micQueueViewportPrefab || !payload ||
        !payload->IsDataType(scripting::editor::AssetDragType) ||
        ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) return;
    const auto path = scripting::editor::DecodeAssetDrag(payload->Data, payload->DataSize, project->ProjectRevision());
    const auto reference = scripting::editor::FromAssetPath<scripting::PrefabReference>(path);
    const auto& scale = ImGui::GetIO().DisplayFramebufferScale;
    if (!reference || !(size.x > 0 && size.y > 0 && scale.x > 0 && scale.y > 0)) return;
    const auto* viewport = ImGui::GetMainViewport();
    const auto* dock = ImGui::DockBuilderGetNode(mSceneDockspace);
    if (!dock || !dock->HostWindow || !dock->CentralNode || !dock->CentralNode->IsEmpty()) return;
    const auto& gui = *ImGui::GetCurrentContext();
    const auto mouse = gui.IO.MousePos;
    const auto* target = ImGui::FindWindowByName("##PrefabViewportTarget");
    // Hover routing uses the previous frame. Also check live window rectangles so a panel
    // appearing or moving over the scene cannot turn a release into a placement behind it.
    for (const auto* window : gui.Windows) {
        if (!window->Active || window->Hidden || window->IsFallbackWindow || window == target ||
            window == dock->HostWindow || window == dock->HostWindow->ParentWindow ||
            window->Viewport->ID != viewport->ID || (window->Flags & ImGuiWindowFlags_Tooltip)) continue;
        if (window->OuterRectClipped.Contains(mouse)) return;
    }
    const ImVec2 min{viewport->Pos.x + origin.x / scale.x, viewport->Pos.y + origin.y / scale.y};
    const ImVec2 max{min.x + size.x / scale.x, min.y + size.y / scale.y};

    // The central dock node is a hit-test hole, not an ImGui window. Put a drop target behind
    // the dock host only during the drag. Other windows keep precedence; ordinary input is unchanged.
    ImGui::SetNextWindowViewport(viewport->ID);
    ImGui::SetNextWindowPos(min);
    ImGui::SetNextWindowSize({max.x - min.x, max.y - min.y});
    const auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDocking |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus;
    if (ImGui::Begin("##PrefabViewportTarget", nullptr, flags)) {
        ImGui::BringWindowToDisplayBack(ImGui::GetCurrentWindow());
        const glm::vec2 pixel{(mouse.x - viewport->Pos.x) * scale.x, (mouse.y - viewport->Pos.y) * scale.y};
        if (const auto point = prefab::ViewportPlacement(projectionView, pixel, origin, size);
            point && ImGui::BeginDragDropTargetCustom({min, max}, ImGui::GetID("ViewportPrefabDrop"))) {
            if (const auto* accepted = ImGui::AcceptDragDropPayload(scripting::editor::AssetDragType);
                accepted && accepted->IsDelivery()) modInstCamData->micQueueViewportPrefab(reference->path, *point);
            ImGui::EndDragDropTarget();
        }
    }
    ImGui::End();
}

#ifdef GAMEENGINE_PHYSX
namespace {
  void drawPhysXMenu(VkRenderData& renderData) {
    if (!ImGui::BeginMenu("PhysX")) {
        return;
    }

    auto& preview = renderData.rdPhysXPreviewOptions;
    ImGui::MenuItem("AABB (Hit Zone Bounds)", nullptr, &preview.box);
    ImGui::MenuItem("Box Collider", nullptr, &preview.boxCollider);
    ImGui::MenuItem("Sphere", nullptr, &preview.sphere);
    ImGui::MenuItem("Capsule", nullptr, &preview.capsule);
    ImGui::MenuItem("Hit Zones", nullptr, &preview.hitZones);
    ImGui::Separator();
    ImGui::TextDisabled("Show on");
    const auto scopeItem = [&](const char* label, PhysXPreviewScope scope) {
        if (ImGui::MenuItem(label, nullptr, preview.scope == scope)) {
            preview.scope = scope;
        }
    };
    scopeItem("All Instances", PhysXPreviewScope::all);
    scopeItem("Selected Instance", PhysXPreviewScope::selected);
    scopeItem("Colliding Instances", PhysXPreviewScope::colliding);
    ImGui::EndMenu();
  }
}
#endif

void UserInterface::createPointLightsWindow() {
    if (!mPointLightsWindowOpen) return;

    const auto drawFields = [](PointLight& light) {
        bool changed = ImGui::DragFloat3("Position (X, Y, Z)", glm::value_ptr(light.position), 0.1f);
        changed |= ImGui::ColorEdit3("Color", glm::value_ptr(light.color));
        changed |= ImGui::DragFloat("Intensity", &light.intensity, 0.05f, 0.0f,
            (std::numeric_limits<float>::max)(), "%.2f", ImGuiSliderFlags_AlwaysClamp);
        changed |= ImGui::DragFloat("Range", &light.range, 0.1f, 0.01f,
            (std::numeric_limits<float>::max)(), "%.2f", ImGuiSliderFlags_AlwaysClamp);
        return changed;
    };

    auto& lights = renderData->rdPointLights;
    bool sceneChanged = false;
    ImGui::SetNextWindowSize(ImVec2(390.0f, 380.0f), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Point Lights", &mPointLightsWindowOpen)) {
        ImGui::TextUnformatted("New point light");
        ImGui::PushID("NewLight");
        drawFields(mNewPointLight);
        ImGui::PopID();

        ImGui::BeginDisabled(lights.size() >= MaxPointLights || !mNewPointLight.isValid());
        if (ImGui::Button("Add to Scene")) {
            lights.push_back(mNewPointLight);
            sceneChanged = true;
        }
        ImGui::EndDisabled();
        if (lights.size() >= MaxPointLights) {
            ImGui::TextDisabled("Point light limit reached.");
        }

        ImGui::Separator();
        ImGui::Text("Scene lights: %zu / %zu", lights.size(), MaxPointLights);
        for (std::size_t i = 0; i < lights.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));

            bool remove = false;
            const std::string label = "Point Light " + std::to_string(i + 1);

            if (ImGui::CollapsingHeader(label.c_str())) {
                PointLight edited = lights[i];

                if (drawFields(edited) && edited.isValid()) {
                    lights[i] = edited;
                    sceneChanged = true;
                }

                // Kamera auf die Lichtquelle zentrieren
                if (ImGui::Button("Center Target")) {

                    auto& cameras = modInstCamData->micCameras;

                    // Standardmäßige FreeCam verwenden
                    if (!cameras.empty() && cameras[0]) {

                        modInstCamData->micSelectedCamera = 0;
                        auto& camera = cameras[0];
                        const float distance = 5.0f;

                        // Aktuelle Blickrichtung berechnen
                        const float yaw = glm::radians(camera->getAzimuth());
                        const float pitch = glm::radians(camera->getElevation());

                        const glm::vec3 direction = glm::normalize(glm::vec3(
                            glm::sin(yaw) * glm::cos(pitch),
                            glm::sin(pitch),
                            -glm::cos(yaw) * glm::cos(pitch)
                        ));

                        // Kameraposition relativ zur Lichtquelle berechnen
                        const glm::vec3 cameraPosition =
                            lights[i].position - direction * distance;

                        camera->setWorldPosition(cameraPosition);

                        // Markierungen der Lichtquellen aktivieren
                        renderData->rdDrawPointLightMarkers = true;
                    }
                }

                ImGui::SameLine();

                remove = ImGui::Button("Remove from Scene");
            }

            ImGui::PopID();

            if (remove) {
                lights.erase(lights.begin() + i);
                sceneChanged = true;
                break;
            }
        }
    }
    ImGui::End();
    if (sceneChanged) modInstCamData->micSetConfigDirtyCallbackFunction(true);
}

void UserInterface::createSsaoWindow() {
    if (!mSsaoWindowOpen) return;

    ImGui::SetNextWindowSize(ImVec2(430.0f, 530.0f), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("SSAO###CacaoSettings", &mSsaoWindowOpen)) {
        ImGui::TextUnformatted("AMD FidelityFX CACAO");
        auto& options = renderData->rdSsao;
        auto& settings = options.settings;
        ImGui::BeginDisabled(!renderData->rdSsaoSupported);
        if (ImGui::Checkbox("Enable SSAO", &options.enabled) && !options.enabled) renderData->rdSsaoStatus = nullptr;
        ImGui::Checkbox("Show occlusion only", &options.showOcclusion);
        ImGui::Checkbox("Half-resolution SSAO", &options.downsampled);
        if (renderData->rdSsaoStatus) ImGui::TextWrapped("%s", renderData->rdSsaoStatus);
        ImGui::Separator();

        int quality = settings.qualityLevel;
        if (ImGui::Combo("Quality", &quality, "Lowest\0Low\0Medium\0High\0Highest (adaptive)\0")) {
            settings.qualityLevel = static_cast<FFX_CACAO_Quality>(quality);
        }
        const auto drag = [](const char* label, float& value, float step, float low, float high, const char* format = "%.2f") {
            float edited = value;
            if (ImGui::DragFloat(label, &edited, step, low, high, format, ImGuiSliderFlags_AlwaysClamp) && std::isfinite(edited)) {
                value = edited;
            }
        };
        drag("Radius", settings.radius, 0.05f, 0.01f, 100000.0f);
        drag("Shadow multiplier", settings.shadowMultiplier, 0.02f, 0.0f, 5.0f);
        drag("Shadow power", settings.shadowPower, 0.02f, 0.5f, 5.0f);
        drag("Shadow clamp", settings.shadowClamp, 0.01f, 0.0f, 1.0f);
        drag("Horizon angle threshold", settings.horizonAngleThreshold, 0.002f, 0.0f, 0.2f, "%.3f");
        drag("Detail shadow strength", settings.detailShadowStrength, 0.02f, 0.0f, 5.0f);

        if (ImGui::CollapsingHeader("Advanced")) {
            bool generateNormals = settings.generateNormals != FFX_CACAO_FALSE;
            if (ImGui::Checkbox("Reconstruct normals from depth", &generateNormals)) settings.generateNormals = generateNormals;
            drag("Fade out start", settings.fadeOutFrom, 0.5f, 0.0f, settings.fadeOutTo - 0.01f);
            drag("Fade out end", settings.fadeOutTo, 0.5f, settings.fadeOutFrom + 0.01f, 100000.0f);
            int blur = static_cast<int>(settings.blurPassCount);
            if (ImGui::SliderInt("Blur passes", &blur, 0, 8, "%d", ImGuiSliderFlags_AlwaysClamp)) settings.blurPassCount = blur;
            drag("Edge sharpness", settings.sharpness, 0.01f, 0.0f, 1.0f);
            ImGui::BeginDisabled(settings.qualityLevel != FFX_CACAO_QUALITY_HIGHEST);
            drag("Adaptive quality limit", settings.adaptiveQualityLimit, 0.01f, 0.0f, 1.0f);
            ImGui::EndDisabled();
            drag("Sample rotation (rad)", settings.temporalSupersamplingAngleOffset, 0.01f, 0.0f, 3.14159265f);
            drag("Sample radius scale", settings.temporalSupersamplingRadiusOffset, 0.01f, 0.01f, 2.0f);
            ImGui::BeginDisabled(!options.downsampled);
            drag("Bilateral sigma squared", settings.bilateralSigmaSquared, 0.05f, 0.0001f, 10000.0f, "%.4f");
            drag("Bilateral similarity sigma", settings.bilateralSimilarityDistanceSigma, 0.001f, 0.0001f, 10000.0f, "%.4f");
            ImGui::EndDisabled();
        }
        if (ImGui::Button("Reset CACAO settings")) {
            settings = SsaoOptions{}.settings;
            options.downsampled = true;
            options.showOcclusion = false;
        }
        ImGui::EndDisabled();
    }
    ImGui::End();
}

void UserInterface::createSettingsWindow() {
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

    static bool showBuildConsole = false;
    bool openScriptPopup = false;
    auto* scripts = modInstCamData->micProjectScripts;
    if (ImGui::BeginMainMenuBar()) {
        if (ImGui::BeginMenu("File")) {
            const bool canChangeScene = !scripts || !scripts->IsCompiling();
            ImGui::MenuItem("New Config", "CTRL+N", &renderData->rdNewConfigRequest, canChangeScene);
            ImGui::MenuItem("Load Config", "CTRL+L", &renderData->rdLoadConfigRequest, canChangeScene);
            ImGui::MenuItem("Save Config", "CTRL+S", &renderData->rdSaveConfigRequest);
            ImGui::MenuItem("Exit", "CTRL+Q", &renderData->rdRequestApplicationExit);
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu("Edit")) {
            ImGui::BeginDisabled(modInstCamData->micSettingsContainer->getUndoSize() == 0);
            if (ImGui::MenuItem("Undo", "CTRL+Z")) {
                modInstCamData->micUndoCallbackFunction();
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(modInstCamData->micSettingsContainer->getRedoSize() == 0);
            if (ImGui::MenuItem("Redo", "CTRL+Y")) {
                modInstCamData->micRedoCallbackFunction();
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

        if (ImGui::BeginMenu("Lighting", renderData->rdApplicationMode == appMode::edit && !mHideEditor)) {
            if (ImGui::MenuItem("Add Point Light...")) {
                if (!mPointLightsWindowOpen) {
                    mNewPointLight = PointLight{};
                    const auto cameraIndex = static_cast<std::size_t>(modInstCamData->micSelectedCamera);
                    if (cameraIndex < modInstCamData->micCameras.size()) {
                        const auto& camera = modInstCamData->micCameras[cameraIndex];
                        mNewPointLight.position = camera->getWorldPosition() + camera->mViewDirection * 5.0f;
                    }
                }
                mPointLightsWindowOpen = true;
                ImGui::SetWindowFocus("Point Lights");
            }
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu("Tools")) {
            const bool canEdit = scripts && !scripts->Name().empty() && renderData->rdApplicationMode == appMode::edit;
            const bool canBuild = canEdit && !scripts->IsCompiling();
            if (ImGui::MenuItem("Open Visual Studio", nullptr, false, canEdit && !scripts->OpeningVisualStudio())) scripts->OpenVisualStudio();
            if (ImGui::MenuItem("Generate Project Files", nullptr, false, canBuild)) scripts->GenerateProjectFiles();
            if (ImGui::MenuItem("Generate Script Debugger Profile", nullptr, false, canBuild)) {
                wchar_t exe[32768];
                const auto length = GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
                if (length && length < std::size(exe)) scripts->GenerateDebugProfile(std::filesystem::path(std::wstring(exe, length)));
            }
            if (ImGui::MenuItem("Create C++ Script...", nullptr, false, canBuild)) openScriptPopup = true;
            ImGui::Separator();
            if (ImGui::MenuItem("Compile Game Scripts", nullptr, false, canBuild)) { scripts->Compile(); showBuildConsole = true; }
            if (ImGui::MenuItem("Cancel Script Build", nullptr, false, canEdit && scripts->IsCompiling())) scripts->CancelBuild();
            if (ImGui::MenuItem("Reload Game Scripts", nullptr, false, canBuild)) scripts->Reload();
            ImGui::MenuItem("Script Build Console", nullptr, &showBuildConsole, scripts != nullptr);
            if (scripts) {
                bool automatic = scripts->AutoCompile();
                if (ImGui::MenuItem("Auto Compile", nullptr, &automatic, canEdit)) scripts->SetAutoCompile(automatic);
                automatic = scripts->AutoReload();
                if (ImGui::MenuItem("Auto Reload", nullptr, &automatic, canEdit)) scripts->SetAutoReload(automatic);
                ImGui::TextDisabled("%s", scripting::BuildStateName(scripts->State()));
            }
            if (!canEdit) ImGui::TextDisabled("Select a project in Edit mode.");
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
            ImGui::MenuItem("UI Editor", nullptr, &mShowGameUIEditor);
            ImGui::MenuItem("Show GameObjects", nullptr, &mShowGameObjects);
            if (ImGui::MenuItem("Draw Skybox", nullptr, &renderData->rdDrawSkybox, !renderData->rdSkyboxFile.empty())) {
                modInstCamData->micSetConfigDirtyCallbackFunction(true);
            }
            ImGui::MenuItem("Point Light Markers", nullptr, &renderData->rdDrawPointLightMarkers);
            if (ImGui::BeginMenu("Script Debug")) {
                ImGui::MenuItem("Draw in Play", nullptr, &renderData->rdDrawScriptDebug);
                constexpr const char* labels[] = {"Gameplay", "Physics", "Navigation", "AI"};
                for (unsigned i = 0; i < std::size(labels); ++i) {
                    const unsigned bit = 1u << i;
                    if (ImGui::MenuItem(labels[i], nullptr, (renderData->rdScriptDebugCategories & bit) != 0))
                        renderData->rdScriptDebugCategories ^= bit;
                }
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem("SSAO", nullptr, mSsaoWindowOpen)) {
                mSsaoWindowOpen = true;
                ImGui::SetWindowFocus("SSAO###CacaoSettings");
            }
            ImGui::EndMenu();
        }

#ifdef GAMEENGINE_PHYSX
        drawPhysXMenu(*renderData);
#endif

        if (!mControlsHelpText.empty()) {
            if (ImGui::BeginMenu("Help")) {
                ImGui::MenuItem("Show Controls", "F1", &renderData->rdShowControlsHelpRequest);
                ImGui::EndMenu();
            }
        }
        ImGui::EndMainMenuBar();
    }
    if (scripts && renderData->rdApplicationMode == appMode::edit) drawCreateScriptPopup(*scripts, openScriptPopup);
    if (scripts && showBuildConsole) drawScriptBuildConsole(*scripts, &showBuildConsole);

    if (renderData->rdApplicationMode == appMode::edit && !mHideEditor) {
        createPointLightsWindow();
    }

    createSsaoWindow();

    /* application exit */
    if (renderData->rdRequestApplicationExit) {
        ImGuiFileDialog::Instance()->Close();
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::OpenPopup("Do you want to quit?");
    }

    if (ImGui::BeginPopupModal("Do you want to quit?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("  Exit Application?  ");

        /* cheating a bit to get buttons more to the center */
        ImGui::Indent();
        if (ImGui::Button("OK") || ImGui::IsKeyPressed(ImGui::GetKeyIndex(ImGuiKey_Enter))) {
            if (modInstCamData->micGetConfigDirtyCallbackFunction()) {
                openUnsavedChangesExitDialog = true;
                renderData->rdRequestApplicationExit = false;
            }
            else {
                renderData->rdAppExitCallbackFunction();
            }
            ImGui::CloseCurrentPopup();
        }

        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGui::GetKeyIndex(ImGuiKey_Escape))) {
            renderData->rdRequestApplicationExit = false;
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
            renderData->rdAppExitCallbackFunction();
            ImGui::CloseCurrentPopup();
        }

        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGui::GetKeyIndex(ImGuiKey_Escape))) {
            renderData->rdRequestApplicationExit = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    /* new config */
    if (renderData->rdNewConfigRequest) {
        if (modInstCamData->micGetConfigDirtyCallbackFunction()) {
            openUnsavedChangesNewDialog = true;
        }
        else {
            modInstCamData->micNewConfigCallbackFunction();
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
            modInstCamData->micNewConfigCallbackFunction();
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
    if (renderData->rdLoadConfigRequest) {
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
            if (modInstCamData->micGetConfigDirtyCallbackFunction()) {
                openUnsavedChangesLoadDialog = true;
            }
            else {
                std::string filePathName = ImGuiFileDialog::Instance()->GetFilePathName();
                loadSuccessful = modInstCamData->micLoadConfigCallbackFunction(filePathName);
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
            loadSuccessful = modInstCamData->micLoadConfigCallbackFunction(filePathName);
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
    if (renderData->rdSaveConfigRequest) {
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
            saveSuccessful = modInstCamData->micSaveConfigCallbackFunction(filePathName);

            if (saveSuccessful) {
                modInstCamData->micSetConfigDirtyCallbackFunction(false);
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

            if (!modInstCamData->micModelAddCallbackFunction(filePathName, true, true)) {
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

            if (!modInstCamData->micLevelAddCallbackFunction(filePathName)) {
                Logger::log(1, "%s error: unable to load level file '%s', unnown error \n", __FUNCTION__, filePathName.c_str());
            }
            else {
                Level level;
                level.fileType = FileType::LEVEL;
                level.level = modInstCamData->micLevels.at(modInstCamData->micSelectedLevel);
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
            "Skybox Images{.png,.jpg,.jpeg,.tga}", config);
    }

    bool skyboxLoadFailed = false;
    if (ImGuiFileDialog::Instance()->Display("ChooseSkyboxFile")) {
        if (ImGuiFileDialog::Instance()->IsOk()) {
            const auto file = ImGuiFileDialog::Instance()->GetFilePathName();
            const std::filesystem::path selected(std::u8string(file.begin(), file.end()));
            std::error_code error;
            const auto relative = std::filesystem::relative(selected, error);
            const auto path = (error || relative.empty() ? selected : relative).generic_u8string();
            skyboxLoadFailed = !modInstCamData->micLoadSkyboxCallbackFunction(std::string(path.begin(), path.end()));
        }
        ImGuiFileDialog::Instance()->Close();
    }
    if (skyboxLoadFailed) ImGui::OpenPopup("Skybox Load Error");
    if (ImGui::BeginPopupModal("Skybox Load Error", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Could not load the skybox. Choose a valid cubemap cross image.");
        if (ImGui::Button("OK")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    /* show help text */
    if (renderData->rdShowControlsHelpRequest && !mControlsHelpText.empty()) {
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
    renderData->rdNewConfigRequest = false;
    renderData->rdLoadConfigRequest = false;
    renderData->rdSaveConfigRequest = false;
    renderData->rdShowControlsHelpRequest = false;

    if (mLoadedLevels && !mHideEditor) {
        levelHierarchy.createFrame();
    }

    if (mShowGameUIEditor && !mHideEditor && renderData->rdApplicationMode == appMode::edit) {
        mGameUIEditorAssets.Update(*renderData, *modInstCamData);
        game_ui::DrawEditor(*modInstCamData, mGameUIEditorAssets);
    } else {
        mGameUIEditorAssets.Clear();
    }

    if (mShowGameObjects && !mHideEditor) {
        gameObjectHierarchy.createFrame(renderData->rdApplicationMode == appMode::edit);
    }

    if (mShowLevelSettings && !mHideEditor) {
        createFrameLevel();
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

void UserInterface::createStatusBar() {
    if (!mStatusBarVisible || mHideEditor) {
        return;
    }

    const ImGuiWindowFlags statusBarFlags =
        ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoScrollbar |
        ImGuiWindowFlags_NoResize;

    // AusgewÃƒÆ’Ã‚Â¯Ãƒâ€šÃ‚Â¿Ãƒâ€šÃ‚Â½hlte Instanz prÃƒÆ’Ã‚Â¯Ãƒâ€šÃ‚Â¿Ãƒâ€šÃ‚Â½fen.
    const int instanceIndex = modInstCamData->micSelectedInstance;
    const auto& instances = modInstCamData->micAssimpInstances;

    if (instanceIndex >= 0 && static_cast<std::size_t>(instanceIndex) < instances.size()) {

        inspectorWindow.mCurrentInstance = instances.at(instanceIndex);
    }
    else {
        // Keine veraltete Instanzreferenz behalten.
        inspectorWindow.mCurrentInstance.reset();
    }

    ImGui::SetNextWindowPos(ImVec2(0.0f, renderData->rdHeight - 35.0f), ImGuiCond_Always);

    ImGui::SetNextWindowSize(ImVec2(renderData->rdWidth, 35.0f));

    ImGui::SetNextWindowBgAlpha(0.5f);

    if (ImGui::Begin("Status", nullptr, statusBarFlags)) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Mode (F10):");
        ImGui::SameLine();

        if (ImGui::Button(renderData->mAppModeMap.at(renderData->rdApplicationMode).c_str())) {
            if (modInstCamData->micSsetAppModeCallbackFunction) {
                modInstCamData->micSsetAppModeCallbackFunction(++renderData->rdApplicationMode);
            }
        }

        // Auch die ausgewÃƒÆ’Ã‚Â¯Ãƒâ€šÃ‚Â¿Ãƒâ€šÃ‚Â½hlte Kamera prÃƒÆ’Ã‚Â¯Ãƒâ€šÃ‚Â¿Ãƒâ€šÃ‚Â½fen.
        const int cameraIndex = modInstCamData->micSelectedCamera;
        const auto& cameras = modInstCamData->micCameras;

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
                glm::length(settings.isAccel), modInstCamData->micMoveStateMap.at(settings.isMoveState).c_str()
            );
        }
        else {
            ImGui::TextUnformatted(" | Keine Instanz ausgewaehlt");
        }
    }

    ImGui::End();
}

void UserInterface::createPositionsWindow() {
    std::shared_ptr<BoundingBox3D> worldBoundaries = modInstCamData->micWorldGetBoundariesCallbackFunction();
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
    const std::vector<BoundingBox3D> treeBoxes = modInstCamData->micOctreeGetBoxesCallbackFunction();
    for (const auto& box : treeBoxes) {
        AABB boxAABB{};
        boxAABB.create(box.getFrontTopLeft());
        boxAABB.addPoint(box.getFrontTopLeft() + box.getSize());

        std::shared_ptr<VkLineMesh> instanceLines = boxAABB.getAABBLines(white);
        mOctreeLines.vertices.insert(mOctreeLines.vertices.end(), instanceLines->vertices.begin(), instanceLines->vertices.end());
    }

    /* draw instance AABBs second */
    for (const auto& instance : modInstCamData->micAssimpInstances) {
        InstanceSettings instSettings = instance->getInstanceSettings();
        int instanceId = instSettings.isInstanceIndexPosition;
        /* skip null instance */
        if (instanceId == 0) {
            continue;
        }

        AABB instanceAABB = instance->getModel()->getVisualBounds(instance->getWorldTransformMatrix());

        const auto iter = std::find_if(modInstCamData->micInstanceCollisions.begin(), modInstCamData->micInstanceCollisions.end(),
            [instanceId](std::pair<int, int> values) {
                return instanceId == values.first || instanceId == values.second;
            });

        std::shared_ptr<VkLineMesh> instanceLines = nullptr;
        if (iter != modInstCamData->micInstanceCollisions.end()) {
            /* colliding instances in red */
            instanceLines = instanceAABB.getAABBLines(red);
        }
        else {
            /* all other instances in yellow */
            instanceLines = instanceAABB.getAABBLines(yellow);
        }
        mOctreeLines.vertices.insert(mOctreeLines.vertices.end(), instanceLines->vertices.begin(), instanceLines->vertices.end());

        /* draw a green box around the selected instance */
        if (modInstCamData->micSelectedInstance == instanceId) {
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

    if (renderData->rdDrawLevelWireframeMiniMap) {
        for (int i = 0; i < renderData->rdLevelWireframeMiniMapMesh->vertices.size(); i += 2) {
            VkLineVertex startVert = renderData->rdLevelWireframeMiniMapMesh->vertices.at(i);
            VkLineVertex endVert = renderData->rdLevelWireframeMiniMapMesh->vertices.at(i + 1);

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

void UserInterface::createFrameLevel() {
    ImGuiIO& io = ImGui::GetIO();
    ImGuiWindowFlags imguiWindowFlags = 0;

    /* clamp manual input on all sliders to min/max */
    ImGuiSliderFlags flags = ImGuiSliderFlags_AlwaysClamp;

    if (ImGui::Begin("Level Settings", &mShowLevelSettings, imguiWindowFlags)) {
        const int levelIndex = modInstCamData->micSelectedLevel;
        const bool validLevel = levelIndex > 0 && static_cast<std::size_t>(levelIndex) < modInstCamData->micLevels.size();
        LevelSettings settings;

        if (validLevel && levelHierarchy.selectedIndex >= 0 &&
            static_cast<std::size_t>(levelHierarchy.selectedIndex) < levelHierarchy.levels.size()) {
            mCurrentLevel = modInstCamData->micLevels[levelIndex];
            settings = mCurrentLevel->getLevelSettings();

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
            ImGui::Text("PhysX Wall Contacts:    %10i", renderData->rdNumberOfCollidingTriangles);
            ImGui::AlignTextToFramePadding();
            ImGui::Text("PhysX Grounded:       %10i", renderData->rdNumberOfCollidingGroundTriangles);

            ImGui::AlignTextToFramePadding();
            ImGui::Text("Max Ground Slope:  ");
            ImGui::SameLine();
            ImGui::SliderFloat("##MaxSlope", &renderData->rdMaxLevelGroundSlopeAngle,
                0.0f, 45.0f, "%.2f", flags);
            if (ImGui::IsItemDeactivatedAfterEdit() || ImGui::IsItemActive()) {
                recreateLevelData = true;
            }

            ImGui::AlignTextToFramePadding();
            ImGui::Text("Nav Stair Height:  ");
            ImGui::SameLine();
            ImGui::SliderFloat("##MaxStairHeight", &renderData->rdMaxStairstepHeight,
                0.1f, 3.0f, "%.2f", flags);
            if (ImGui::IsItemDeactivatedAfterEdit() || ImGui::IsItemActive()) {
                recreateLevelData = true;
            }

            ImGui::AlignTextToFramePadding();
            ImGui::Text("PhysX Gravity:     ");
            ImGui::SameLine();
            ImGui::Checkbox("##EnableGravity", &renderData->rdEnablePhysXGravity);

#ifdef GAMEENGINE_PHYSX
            ImGui::AlignTextToFramePadding();
            ImGui::Text("Draw Level Collision:");
            ImGui::SameLine();
            ImGui::Checkbox("##DrawLevelCollision", &renderData->rdDrawPhysXContactTriangles);
#endif

            ImGui::AlignTextToFramePadding();
            ImGui::Text("Draw Wireframe:    ");
            ImGui::SameLine();
            ImGui::Checkbox("##DrawLevelWireframe", &renderData->rdDrawLevelWireframe);

            ImGui::AlignTextToFramePadding();
            ImGui::Text("Draw Wire Map:     ");
            ImGui::SameLine();
            ImGui::Checkbox("##DrawLevelWireframeMiniMap", &renderData->rdDrawLevelWireframeMiniMap);

            ImGui::AlignTextToFramePadding();
            ImGui::Text("Draw Nav Octree:       ");
            ImGui::SameLine();
            ImGui::Checkbox("##DrawLevelOctree", &renderData->rdDrawLevelOctree);

            ImGui::AlignTextToFramePadding();
            ImGui::Text("Octree Max Depth:  ");
            ImGui::SameLine();
            ImGui::SliderInt("##LevelOctreeMaxDepth", &renderData->rdLevelOctreeMaxDepth, 1, 10, "%d", flags);
            if (ImGui::IsItemDeactivatedAfterEdit() || ImGui::IsItemActive()) {
                recreateLevelData = true;
            }

            ImGui::AlignTextToFramePadding();
            ImGui::Text("Octree Threshold:  ");
            ImGui::SameLine();
            ImGui::SliderInt("##LevelOctreeThreshold", &renderData->rdLevelOctreeThreshold, 1, 20, "%d", flags);
            if (ImGui::IsItemDeactivatedAfterEdit() || ImGui::IsItemActive()) {
                recreateLevelData = true;
            }

            ImGui::AlignTextToFramePadding();
            ImGui::Text("Draw PhysX Grounded:  ");
            ImGui::SameLine();
            ImGui::Checkbox("##DrawGroundTriangles", &renderData->rdDrawGroundTriangles);

            ImGui::AlignTextToFramePadding();
            ImGui::Text("Draw Neighbor Tris:");
            ImGui::SameLine();
            ImGui::Checkbox("##DrawGroundNeihgbors", &renderData->rdDrawNeighborTriangles);

            ImGui::AlignTextToFramePadding();
            ImGui::Text("Draw Instance Path:");
            ImGui::SameLine();
            ImGui::Checkbox("##DrawInstancePaths", &renderData->rdDrawInstancePaths);

            mCurrentLevel->setLevelSettings(settings);
            if (recreateLevelData) {
                modInstCamData->micLevelGenerateLevelDataCallbackFunction();
            }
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

void UserInterface::render() {
    // Falls die Steuerung verÃƒÆ’Ã‚Â¯Ãƒâ€šÃ‚Â¿Ãƒâ€šÃ‚Â½ndert wird, erscheint dieses Fenster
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
    ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), renderData->rdImGuiCommandBuffer);
}

void UserInterface::cleanup() {
  mGameUIEditorAssets.Clear();
  ImGui_ImplVulkan_Shutdown();
  ImGui_ImplGlfw_Shutdown();

  ImNodes::DestroyContext();
  vkDestroyDescriptorPool(renderData->rdVkbDevice.device, renderData->rdImguiDescriptorPool, nullptr);
  ImGui::DestroyContext();
}
