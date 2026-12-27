#pragma once

#include <string>
#include <vector>
#include <algorithm>

#include <glm/glm.hpp>
#include <glm/gtx/quaternion.hpp>

#include <assimp/anim.h>

class AssimpAnimChannel {
  public:
    void loadChannelData(aiNodeAnim* nodeAnim, float maxClipDuration);
    std::string getTargetNodeName();
    float getMaxTime();
    struct Pose { glm::vec3 translation{0}; glm::quat rotation{1, 0, 0, 0}; glm::vec3 scale{1}; };
    /// Sample the same quantized lookup rows sent to the skinning shader.
    Pose sampleLookup(float timestamp) const;

    const std::vector<glm::vec4>& getTranslationData();
    const std::vector<glm::vec4>& getRotationData();
    const std::vector<glm::vec4>& getScalingData();

    float getInvTranslationScaling();
    float getInvRotationScaling();
    float getInvScaleScaling();

    int getBoneId();
    void setBoneId(unsigned int id);

  private:
    std::string mNodeName;

    /* every entry here has the same index as the timing for that key type */
    std::vector<glm::vec4> mTranslations{};
    std::vector<glm::vec4> mScalings{};
    std::vector<glm::vec4> mRotations{};

    const int LOOKUP_TABLE_WIDTH = 1023;

    int mNumTranslations = 0;
    int mNumScalings = 0;
    int mNumRotations = 0;

    float mInvTranslateTimeScaleFactor = 0.0f;
    float mInvScaleTimeScaleFactor = 0.0f;
    float mInvRotateTimeScaleFactor = 0.0f;

    int mBoneId = -1;
};
