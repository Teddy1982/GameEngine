#include "../src/model/AssimpModel.h"

// Data-only definitions for the renderer-owned model accessors, so the real
// instance and undo/redo implementations can be linked without Vulkan loading.
glm::mat4 AssimpModel::getRootTranformationMatrix() { return mRootTransformMatrix; }
std::string AssimpModel::getModelFileName() { return mModelSettings.msModelFilename; }
std::string AssimpModel::getModelFileNamePath() { return mModelSettings.msModelFilenamePath; }
const std::vector<std::shared_ptr<AssimpAnimClip>>& AssimpModel::getAnimClips() { return mAnimClips; }
const std::vector<std::shared_ptr<AssimpBone>>& AssimpModel::getBoneList() { return mBoneList; }
float AssimpModel::getMaxClipDuration() { return mMaxClipDuration; }
ModelSettings& AssimpModel::getModelSettings() { return mModelSettings; }
bool AssimpModel::hasAnimMeshes() { return false; }
const std::vector<std::string> AssimpModel::getBoneNameList() { return {}; }

bool AssimpModel::hasAnimations() { return !mAnimClips.empty(); }

struct HeadlessAnimationFixture {
  static std::shared_ptr<AssimpModel> Create(bool cyclic) {
    auto model = std::make_shared<AssimpModel>();
    const auto offset = glm::translate(glm::mat4(1), glm::vec3(-12, 0, 0));
    model->mBoneList.push_back(std::make_shared<AssimpBone>(0, "Root", offset));
    model->mBoneList.push_back(std::make_shared<AssimpBone>(1, "Hand", offset));
    model->mBoneParentIndexList = {cyclic ? 1 : -1, 0};
    // Two clips with different ticks-per-second on one shared lookup timeline.
    for (const auto& pair : {std::pair{"Walk", 24.0}, std::pair{"Pose", 48.0}}) {
      aiAnimation imported{};
      imported.mName.Set(pair.first);
      imported.mDuration = 24.0;
      imported.mTicksPerSecond = pair.second;
      const bool hasHand = pair.second == 24.0;
      imported.mNumChannels = hasHand ? 2 : 1;
      imported.mChannels = new aiNodeAnim*[imported.mNumChannels]{new aiNodeAnim{}};
      auto& channel = *imported.mChannels[0];
      channel.mNodeName.Set("Root");
      channel.mNumPositionKeys = 2;
      channel.mPositionKeys = new aiVectorKey[2];
      channel.mPositionKeys[1].mTime = 24;
      channel.mPositionKeys[1].mValue.x = 2;
      channel.mNumRotationKeys = 1;
      channel.mRotationKeys = new aiQuatKey[1];
      channel.mNumScalingKeys = 1;
      channel.mScalingKeys = new aiVectorKey[1];
      channel.mScalingKeys[0].mValue = aiVector3D(1, 1, 1);
      if (hasHand) {
        auto& hand = *(imported.mChannels[1] = new aiNodeAnim{});
        hand.mNodeName.Set("Hand");
        hand.mNumPositionKeys = 1;
        hand.mPositionKeys = new aiVectorKey[1];
        hand.mPositionKeys[0].mValue.y = 2;
        hand.mNumRotationKeys = 1;
        hand.mRotationKeys = new aiQuatKey[1];
        hand.mRotationKeys[0].mValue.w = hand.mRotationKeys[0].mValue.z = std::sqrt(0.5f);
      }
      auto clip = std::make_shared<AssimpAnimClip>();
      clip->addChannels(&imported, 24.0f, model->mBoneList);
      model->mAnimClips.push_back(clip);
    }
    model->mMaxClipDuration = 24.0f;
    return model;
  }
};
std::shared_ptr<AssimpModel> MakeHeadlessAnimatedModel(bool cyclic) { return HeadlessAnimationFixture::Create(cyclic); }
