#include "AssimpAnimChannel.h"

#include "../tools/Logger.h"

namespace {
// Imported channels can contain a single key. Keep the existing per-channel
// normalized lookup, but clamp interpolation to valid key pairs and include the endpoint.
template<class Key, class Value, class Sample>
void buildLookup(const Key* keys, unsigned count, int width, std::vector<glm::vec4>& result, Value fallback, Sample sample) {
  result.clear();
  result.reserve(width);
  if (!keys || !count || !std::isfinite(keys[0].mTime) || !std::isfinite(keys[count - 1].mTime)) {
    result.assign(width, fallback);
    return;
  }
  const double end = std::max(0.0, keys[count - 1].mTime);
  unsigned key = 0;
  for (int i = 0; i < width; ++i) {
    const double time = end * i / (width - 1);
    while (key + 1 < count && keys[key + 1].mTime <= time) ++key;
    const auto& a = keys[key];
    const auto& b = keys[std::min(key + 1, count - 1)];
    const double duration = b.mTime - a.mTime;
    const float weight = std::isfinite(duration) && duration > 0 ?
        static_cast<float>(std::clamp((time - a.mTime) / duration, 0.0, 1.0)) : 0;
    result.push_back(sample(a.mValue, b.mValue, weight));
  }
}
}

void AssimpAnimChannel::loadChannelData(aiNodeAnim* nodeAnim, float maxClipDuration) {
  mNodeName = nodeAnim->mNodeName.C_Str();
  mNumTranslations = nodeAnim->mNumPositionKeys;
  mNumRotations = nodeAnim->mNumRotationKeys;
  mNumScalings = nodeAnim->mNumScalingKeys;
  const float inverse = std::isfinite(maxClipDuration) && maxClipDuration > 0 ?
      (LOOKUP_TABLE_WIDTH - 1) / maxClipDuration : 0;
  mInvTranslateTimeScaleFactor = mInvScaleTimeScaleFactor = mInvRotateTimeScaleFactor = inverse;
  const auto vector = [](const aiVector3D& a, const aiVector3D& b, float weight) {
    return glm::vec4(glm::mix(glm::vec3(a.x, a.y, a.z), glm::vec3(b.x, b.y, b.z), weight), 1.0f);
  };
  buildLookup(nodeAnim->mPositionKeys, nodeAnim->mNumPositionKeys, LOOKUP_TABLE_WIDTH, mTranslations, glm::vec4(0, 0, 0, 1), vector);
  buildLookup(nodeAnim->mScalingKeys, nodeAnim->mNumScalingKeys, LOOKUP_TABLE_WIDTH, mScalings, glm::vec4(1), vector);
  buildLookup(nodeAnim->mRotationKeys, nodeAnim->mNumRotationKeys, LOOKUP_TABLE_WIDTH, mRotations, glm::vec4(0, 0, 0, 1),
      [](const aiQuaternion& a, const aiQuaternion& b, float weight) {
        const auto rotation = glm::normalize(glm::slerp(glm::quat(a.w, a.x, a.y, a.z), glm::quat(b.w, b.x, b.y, b.z), weight));
        if (!std::isfinite(rotation.w)) return glm::vec4(0, 0, 0, 1);
        return glm::vec4(rotation.x, rotation.y, rotation.z, rotation.w);
      });
}

AssimpAnimChannel::Pose AssimpAnimChannel::sampleLookup(float timestamp) const {
  const auto lookup = [timestamp](const std::vector<glm::vec4>& row, float inverse, glm::vec4 fallback) {
    // Row metadata is not part of the CPU vector. Clamp before the cast to avoid overflow.
    if (row.empty() || !std::isfinite(inverse) || inverse < 0) return fallback;
    const auto index = static_cast<std::size_t>(std::clamp(timestamp * inverse, 0.0f, static_cast<float>(row.size() - 1)));
    return row[index];
  };
  if (!std::isfinite(timestamp) || timestamp < 0) return {};
  const auto rotation = lookup(mRotations, mInvRotateTimeScaleFactor, {0, 0, 0, 1});
  return {glm::vec3(lookup(mTranslations, mInvTranslateTimeScaleFactor, {0, 0, 0, 1})),
      glm::quat(rotation.w, rotation.x, rotation.y, rotation.z),
      glm::vec3(lookup(mScalings, mInvScaleTimeScaleFactor, glm::vec4(1)))};
}

std::string AssimpAnimChannel::getTargetNodeName() {
  return mNodeName;
}

float AssimpAnimChannel::getMaxTime() {
  return std::max(std::max(mNumRotations, mNumTranslations), mNumScalings);
}

int AssimpAnimChannel::getBoneId() {
  return mBoneId;
}

void AssimpAnimChannel::setBoneId(unsigned int id) {
  mBoneId = id;
}

const std::vector<glm::vec4>& AssimpAnimChannel::getTranslationData() {
  return mTranslations;
}

const std::vector<glm::vec4>& AssimpAnimChannel::getScalingData() {
  return mScalings;
}

const std::vector<glm::vec4>& AssimpAnimChannel::getRotationData() {
  return mRotations;
}

float AssimpAnimChannel::getInvTranslationScaling() {
  return mInvTranslateTimeScaleFactor;
}

float AssimpAnimChannel::getInvRotationScaling() {
  return mInvRotateTimeScaleFactor;
}

float AssimpAnimChannel::getInvScaleScaling() {
  return mInvScaleTimeScaleFactor;
}
