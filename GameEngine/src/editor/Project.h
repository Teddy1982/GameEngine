#pragma once

#include <filesystem>
#include <string>

#include "../vulkan/ModelInstanceCamData.h"
#include "../scripting/InputActions.h"

namespace scripting { class ProjectScripts; }

class ProjectWindow {
public:
    void setModelInstanceCamData(ModelInstanceCamData& data) { modInstCamData = &data; }
    void createFrame(bool allowEditing);

private:
    void openAsset(const std::filesystem::path& path);
    void drawInputSettings(scripting::ProjectScripts& project);
    scripting::InputCatalog mInputDraft;
    std::string mNewInput;
    ModelInstanceCamData* modInstCamData = nullptr;
    std::string mDisplayedProject;
    std::string mNewTag, mLayerLabel;
    int mLayerSlot = 1;
    int mCollisionLayerA = 0, mCollisionLayerB = 1;
    std::filesystem::path mDirectory;
    std::filesystem::path mSelectedFile;
};
