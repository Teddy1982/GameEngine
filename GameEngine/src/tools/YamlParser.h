#pragma once

#include <string>
#include <vector>
#include <unordered_map>
#include <yaml-cpp/yaml.h>

#include "YamlParserTypes.h"
#include "../vulkan/ModelInstanceCamData.h"
#include "../model/InstanceSettings.h"
#include "CameraSettings.h"
#include "../model/ModelSettings.h"
#include "../model/BehaviorData.h"
#include "../model/LevelSettings.h"
#include "../vulkan/VkRenderData.h"
#include "../vulkan/Enums.h"

class YamlParser {
  public:
    /* loading */
    bool loadYamlFile(std::string fileName);
    std::string getFileName();
    std::string getFileVersion();

    std::vector<ModelSettings> getModelConfigs();
    std::vector<ExtendedInstanceSettings> getInstanceConfigs();
    std::vector<CameraSettings> getCameraConfigs();
    std::vector<ExtendedBehaviorData> getBehaviorData();
    std::vector<LevelSettings> getLevelConfigs();
    SoundAssetMap getSoundAssets();
    AudioMixSettings getAudioMixSettings() const;
    std::vector<PointLight> getPointLights();
    std::optional<game_ui::Document> getGameUI() const;
    bool isEmptySequence(const std::string& key) const;

    int getSelectedModelNum();
    int getSelectedInstanceNum();
    int getSelectedCameraNum();
    int getSelectedLevelNum();
    bool getHighlightActivated();

    glm::vec3 getCameraPosition();
    float getCameraElevation();
    float getCameraAzimuth();

    bool getInteractionEnabled();
    float getInteractionFOV();
    float getInteractionMinRange();
    float getInteractionMaxRange();

    bool getGravityEnabled();
    float getMaxGroundSlopeAngle();
    float getMaxStairStepHeight();
    bool getIKEnabled();
    int getIKNumIterations();
    bool getNavEnabled();
    bool getSkyboxEnabled();
    std::string getSkyboxFile() const;
    float getFogDensity();
    float getLightSourceAngleEastWest();
    float getLightSourceAngleNorthSouth();
    float getLightSouceIntensity();
    glm::vec3 getLightSourceColor();
    bool getTimeOfDayEnabled();
    float getTimeOfDayScaleFactor();
    timeOfDay getTimeOfDayPreset();

    /* saving */
    bool createConfigFile(VkRenderData renderData, ModelInstanceCamData modInstCamData);
    bool writeYamlFile(std::string fileName);

    /* misc */
    bool hasKey(std::string key);
    bool getValue(std::string key, std::string& value);

  private:
    void createInstanceToCamMap(ModelInstanceCamData modInstCamData);
    std::unordered_map<int, std::vector<std::string>> mInstanceToCamMap;

    std::string mYamlFileName;
    YAML::Node mYamlNode{};
    YAML::Emitter mYamlEmit{};

    const std::string mYamlConfigFileVersion = "10.0";
    std::string mYamlFileVersion;
};
