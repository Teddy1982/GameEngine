#include "SsaoPass.h"
#include "Shader.h"
#include "../tools/Logger.h"

#include <ffx_cacao_impl.h>
#include <array>

namespace {
constexpr VkFormat OutputFormat = VK_FORMAT_R32_SFLOAT;
constexpr auto ReadLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
constexpr auto DepthLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
constexpr auto NormalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
constexpr VkPipelineStageFlags DepthStages = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;

VkImageMemoryBarrier transition(VkImage image, VkImageAspectFlags aspect, VkImageLayout oldLayout,
    VkImageLayout newLayout, VkAccessFlags src, VkAccessFlags dst) {
  VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
  barrier.srcAccessMask = src;
  barrier.dstAccessMask = dst;
  barrier.oldLayout = oldLayout;
  barrier.newLayout = newLayout;
  barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.image = image;
  barrier.subresourceRange = {aspect, 0, 1, 0, 1};
  return barrier;
}

FFX_CACAO_VkContext* context(std::vector<std::byte>& storage) {
  return reinterpret_cast<FFX_CACAO_VkContext*>(storage.data());
}

struct CompositeConstants {
  int32_t x, y;
  uint32_t debug, srgbAttachment;
};
}

bool SsaoPass::makeImage(VkRenderData& data, Image& image, VkExtent2D extent, VkFormat format,
    VkImageAspectFlags aspect, VkImageUsageFlags usage) {
  VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  info.imageType = VK_IMAGE_TYPE_2D;
  info.format = format;
  info.extent = {extent.width, extent.height, 1};
  info.mipLevels = info.arrayLayers = 1;
  info.samples = VK_SAMPLE_COUNT_1_BIT;
  info.tiling = VK_IMAGE_TILING_OPTIMAL;
  info.usage = usage;
  VmaAllocationCreateInfo alloc{};
  alloc.usage = VMA_MEMORY_USAGE_GPU_ONLY;
  if (vmaCreateImage(data.rdAllocator, &info, &alloc, &image.image, &image.allocation, nullptr) != VK_SUCCESS) return false;

  VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  view.image = image.image;
  view.viewType = VK_IMAGE_VIEW_TYPE_2D;
  view.format = format;
  view.subresourceRange = {aspect, 0, 1, 0, 1};
  return vkCreateImageView(data.rdVkbDevice.device, &view, nullptr, &image.view) == VK_SUCCESS;
}

void SsaoPass::destroyImage(VkRenderData& data, Image& image) {
  vkDestroyImageView(data.rdVkbDevice.device, image.view, nullptr);
  if (image.image) vmaDestroyImage(data.rdAllocator, image.image, image.allocation);
  image = {};
}

bool SsaoPass::init(VkRenderData& data) {
  const VkDevice device = data.rdVkbDevice.device;
  const FFX_CACAO_VkCreateInfo cacaoInfo{data.rdVkbPhysicalDevice.physical_device, device, 0};
  mContext.resize(FFX_CACAO_VkGetContextSize());
  const auto status = FFX_CACAO_VkInitContext(context(mContext), &cacaoInfo);
  if (status != FFX_CACAO_STATUS_OK) {
    Logger::log(1, "CACAO context initialization failed (%d)\n", status);
    mContext.clear();
    return false;
  }
  VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  sampler.magFilter = sampler.minFilter = VK_FILTER_NEAREST;
  sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  if (vkCreateSampler(device, &sampler, nullptr, &mSampler) != VK_SUCCESS) return false;

  const VkDescriptorSetLayoutBinding bindings[] = {
    {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
    {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}
  };
  VkDescriptorSetLayoutCreateInfo setInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  setInfo.bindingCount = 2;
  setInfo.pBindings = bindings;
  if (vkCreateDescriptorSetLayout(device, &setInfo, nullptr, &mSetLayout) != VK_SUCCESS) return false;

  const VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2};
  VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  poolInfo.maxSets = 1;
  poolInfo.poolSizeCount = 1;
  poolInfo.pPoolSizes = &poolSize;
  if (vkCreateDescriptorPool(device, &poolInfo, nullptr, &mPool) != VK_SUCCESS) return false;
  VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  alloc.descriptorPool = mPool;
  alloc.descriptorSetCount = 1;
  alloc.pSetLayouts = &mSetLayout;
  if (vkAllocateDescriptorSets(device, &alloc, &mSet) != VK_SUCCESS) return false;

  const VkPushConstantRange push{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(CompositeConstants)};
  VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  layoutInfo.setLayoutCount = 1;
  layoutInfo.pSetLayouts = &mSetLayout;
  layoutInfo.pushConstantRangeCount = 1;
  layoutInfo.pPushConstantRanges = &push;
  if (vkCreatePipelineLayout(device, &layoutInfo, nullptr, &mLayout) != VK_SUCCESS) return false;

  const VkShaderModule vert = Shader::loadShader(device, "shader/ssao_composite.vert.spv");
  const VkShaderModule frag = Shader::loadShader(device, "shader/ssao_composite.frag.spv");
  if (vert && frag) {
    VkPipelineShaderStageCreateInfo stages[] = {
      {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vert, "main", nullptr},
      {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, frag, "main", nullptr}
    };
    VkPipelineVertexInputStateCreateInfo vertices{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount = viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    VkPipelineColorBlendAttachmentState blend{};
    blend.blendEnable = VK_TRUE;
    // RGB = AO * existing scene color; preserve swapchain alpha.
    blend.srcColorBlendFactor = VK_BLEND_FACTOR_ZERO;
    blend.dstColorBlendFactor = VK_BLEND_FACTOR_SRC_COLOR;
    blend.colorBlendOp = VK_BLEND_OP_ADD;
    blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
    VkPipelineColorBlendStateCreateInfo color{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    color.attachmentCount = 1;
    color.pAttachments = &blend;
    const VkDynamicState states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = states;
    VkGraphicsPipelineCreateInfo pipeline{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pipeline.stageCount = 2;
    pipeline.pStages = stages;
    pipeline.pVertexInputState = &vertices;
    pipeline.pInputAssemblyState = &assembly;
    pipeline.pViewportState = &viewport;
    pipeline.pRasterizationState = &raster;
    pipeline.pMultisampleState = &samples;
    pipeline.pDepthStencilState = &depth;
    pipeline.pColorBlendState = &color;
    pipeline.pDynamicState = &dynamic;
    pipeline.layout = mLayout;
    pipeline.renderPass = data.rdLineRenderpass;
    if (vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipeline, nullptr, &mPipeline) == VK_SUCCESS) {
      blend.blendEnable = VK_FALSE;
      mReady = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipeline, nullptr, &mDebugPipeline) == VK_SUCCESS;
    }
  }
  vkDestroyShaderModule(device, frag, nullptr);
  vkDestroyShaderModule(device, vert, nullptr);
  return mReady;
}

bool SsaoPass::prepare(VkRenderData& data, VkExtent2D extent) {
  // CACAO always allocates four depth mips, including in its lowest quality mode.
  const uint32_t minimum = data.rdSsao.downsampled ? 29 : 15;
  if (extent.width < minimum || extent.height < minimum) {
    data.rdSsaoStatus = "Scene viewport is too small for CACAO.";
    return false;
  }
  if (!mReady && !init(data)) {
    cleanup(data);
    data.rdSsaoSupported = false;
    data.rdSsaoStatus = "Could not initialize the Vulkan SSAO pass. See the log.";
    return false;
  }
  if (mViewportReady && extent.width == mExtent.width && extent.height == mExtent.height && mDownsampled == data.rdSsao.downsampled) return true;

  releaseViewport(data);
  const auto inputUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
  // Copy depth into an identically formatted image cropped to the docked scene viewport.
  if (makeImage(data, mDepth, extent, data.rdDepthFormat, VK_IMAGE_ASPECT_DEPTH_BIT, inputUsage) &&
      makeImage(data, mNormals, extent, VkRenderData::rdSceneNormalFormat, VK_IMAGE_ASPECT_COLOR_BIT, inputUsage) &&
      makeImage(data, mOutput, extent, OutputFormat, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT)) {
    const FFX_CACAO_VkScreenSizeInfo info{extent.width, extent.height, mDepth.view, mNormals.view,
        mOutput.image, mOutput.view, static_cast<FFX_CACAO_Bool>(data.rdSsao.downsampled)};
    const auto status = FFX_CACAO_VkInitScreenSizeDependentResources(context(mContext), &info);
    if (status == FFX_CACAO_STATUS_OK) {
      mViewportReady = true;
      mExtent = extent;
      mDownsampled = data.rdSsao.downsampled;
      const VkDescriptorImageInfo images[] = {{mSampler, mOutput.view, ReadLayout}, {mSampler, mDepth.view, ReadLayout}};
      VkWriteDescriptorSet writes[2]{};
      for (uint32_t i = 0; i < 2; ++i) {
        writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[i].dstSet = mSet;
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[i].pImageInfo = &images[i];
      }
      vkUpdateDescriptorSets(data.rdVkbDevice.device, 2, writes, 0, nullptr);
      return true;
    }
    Logger::log(1, "CACAO viewport initialization failed (%d)\n", status);
  }
  releaseViewport(data);
  data.rdSsao.enabled = false;
  data.rdSsaoStatus = "Could not allocate SSAO resources. Try a smaller viewport or enable SSAO again.";
  return false;
}

bool SsaoPass::dispatch(VkRenderData& data, VkCommandBuffer cmd, VkRect2D region, const glm::mat4& projection) {
  const auto transferSrc = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
  const auto transferDst = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  const std::array before{
    transition(data.rdDepthImage, VK_IMAGE_ASPECT_DEPTH_BIT, DepthLayout, transferSrc, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT),
    transition(data.rdSceneNormalImage, VK_IMAGE_ASPECT_COLOR_BIT, NormalLayout, transferSrc, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT),
    transition(mDepth.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED, transferDst, 0, VK_ACCESS_TRANSFER_WRITE_BIT),
    transition(mNormals.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, transferDst, 0, VK_ACCESS_TRANSFER_WRITE_BIT)
  };
  vkCmdPipelineBarrier(cmd, DepthStages | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
      0, 0, nullptr, 0, nullptr, static_cast<uint32_t>(before.size()), before.data());
  const auto copy = [&](VkImage src, VkImage dst, VkImageAspectFlags aspect) {
    VkImageCopy area{};
    area.srcSubresource = area.dstSubresource = {aspect, 0, 0, 1};
    area.srcOffset = {region.offset.x, region.offset.y, 0};
    area.extent = {region.extent.width, region.extent.height, 1};
    vkCmdCopyImage(cmd, src, transferSrc, dst, transferDst, 1, &area);
  };
  copy(data.rdDepthImage, mDepth.image, VK_IMAGE_ASPECT_DEPTH_BIT);
  copy(data.rdSceneNormalImage, mNormals.image, VK_IMAGE_ASPECT_COLOR_BIT);

  const std::array after{
    transition(data.rdDepthImage, VK_IMAGE_ASPECT_DEPTH_BIT, transferSrc, DepthLayout, VK_ACCESS_TRANSFER_READ_BIT,
        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT),
    transition(mDepth.image, VK_IMAGE_ASPECT_DEPTH_BIT, transferDst, ReadLayout, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT),
    transition(mNormals.image, VK_IMAGE_ASPECT_COLOR_BIT, transferDst, ReadLayout, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT)
  };
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, DepthStages | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
      0, 0, nullptr, 0, nullptr, static_cast<uint32_t>(after.size()), after.data());

  // GLM's columns match CACAO's row-vector matrix rows. Undo Vulkan's screen Y flip:
  // CACAO already flips screen Y and reconstructs view space with +Z forward.
  FFX_CACAO_Matrix4x4 cacaoProjection{};
  for (int col = 0; col < 4; ++col) {
    for (int row = 0; row < 4; ++row) cacaoProjection.elements[col][row] = projection[col][row];
  }
  cacaoProjection.elements[1][1] *= -1.0f;
  const FFX_CACAO_Matrix4x4 identity{{{1,0,0,0}, {0,1,0,0}, {0,0,1,0}, {0,0,0,1}}};
  const auto status = FFX_CACAO_VkUpdateSettings(context(mContext), &data.rdSsao.settings);
  if (status != FFX_CACAO_STATUS_OK || FFX_CACAO_VkDraw(context(mContext), cmd, &cacaoProjection, &identity) != FFX_CACAO_STATUS_OK) {
    data.rdSsao.enabled = false;
    data.rdSsaoStatus = "CACAO dispatch failed.";
    return false;
  }
  // CACAO finishes by transitioning AO to ReadLayout for compute readers. Also make it visible to fragments.
  VkMemoryBarrier ready{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
  ready.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
  ready.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
      0, 1, &ready, 0, nullptr, 0, nullptr);
  return true;
}

void SsaoPass::composite(VkRenderData& data, VkCommandBuffer cmd, VkRect2D region) const {
  const auto format = data.rdVkbSwapchain.image_format;
  const bool srgb = format == VK_FORMAT_B8G8R8A8_SRGB || format == VK_FORMAT_R8G8B8A8_SRGB || format == VK_FORMAT_A8B8G8R8_SRGB_PACK32;
  const CompositeConstants push{region.offset.x, region.offset.y, data.rdSsao.showOcclusion, srgb};
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, data.rdSsao.showOcclusion ? mDebugPipeline : mPipeline);
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, mLayout, 0, 1, &mSet, 0, nullptr);
  vkCmdPushConstants(cmd, mLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
  vkCmdDraw(cmd, 3, 1, 0, 0);
}

void SsaoPass::releaseViewport(VkRenderData& data) {
  if (mViewportReady) FFX_CACAO_VkDestroyScreenSizeDependentResources(context(mContext));
  mViewportReady = false;
  destroyImage(data, mOutput);
  destroyImage(data, mNormals);
  destroyImage(data, mDepth);
}

void SsaoPass::cleanup(VkRenderData& data) {
  releaseViewport(data);
  if (!mContext.empty()) FFX_CACAO_VkDestroyContext(context(mContext));
  mContext.clear();
  const auto device = data.rdVkbDevice.device;
  vkDestroyPipeline(device, mPipeline, nullptr);
  vkDestroyPipeline(device, mDebugPipeline, nullptr);
  vkDestroyPipelineLayout(device, mLayout, nullptr);
  vkDestroyDescriptorPool(device, mPool, nullptr);
  vkDestroyDescriptorSetLayout(device, mSetLayout, nullptr);
  vkDestroySampler(device, mSampler, nullptr);
  mPipeline = mDebugPipeline = VK_NULL_HANDLE;
  mLayout = VK_NULL_HANDLE;
  mPool = VK_NULL_HANDLE;
  mSetLayout = VK_NULL_HANDLE;
  mSampler = VK_NULL_HANDLE;
  mReady = false;
}
