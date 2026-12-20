#pragma once

#include <vector>
#include "VkRenderData.h"

// Owns the Vulkan CACAO context and the resources for one scene viewport.
class SsaoPass {
public:
  bool prepare(VkRenderData& data, VkExtent2D extent);
  bool dispatch(VkRenderData& data, VkCommandBuffer cmd, VkRect2D region, const glm::mat4& projection);
  void composite(VkRenderData& data, VkCommandBuffer cmd, VkRect2D region) const;
  void releaseViewport(VkRenderData& data);
  void cleanup(VkRenderData& data);

private:
  struct Image {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
  };
  static bool makeImage(VkRenderData& data, Image& image, VkExtent2D extent, VkFormat format,
      VkImageAspectFlags aspect, VkImageUsageFlags usage);
  static void destroyImage(VkRenderData& data, Image& image);
  bool init(VkRenderData& data);

  std::vector<std::byte> mContext;
  bool mReady = false;
  bool mViewportReady = false;
  bool mDownsampled = false;
  VkExtent2D mExtent{};
  Image mDepth, mNormals, mOutput;
  VkSampler mSampler = VK_NULL_HANDLE;
  VkDescriptorSetLayout mSetLayout = VK_NULL_HANDLE;
  VkDescriptorPool mPool = VK_NULL_HANDLE;
  VkDescriptorSet mSet = VK_NULL_HANDLE;
  VkPipelineLayout mLayout = VK_NULL_HANDLE;
  VkPipeline mPipeline = VK_NULL_HANDLE;
  VkPipeline mDebugPipeline = VK_NULL_HANDLE;
};
