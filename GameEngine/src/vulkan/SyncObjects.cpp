#include "SyncObjects.h"
#include "../tools/Logger.h"

#include <VkBootstrap.h>

bool SyncObjects::init(VkRenderData &renderData) {
  VkFenceCreateInfo fenceInfo{};
  fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
  fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;

  VkSemaphoreCreateInfo semaphoreInfo{};
  semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

  if (vkCreateSemaphore(renderData.rdVkbDevice.device, &semaphoreInfo, nullptr, &renderData.rdPresentSemaphore) != VK_SUCCESS ||
      vkCreateSemaphore(renderData.rdVkbDevice.device, &semaphoreInfo, nullptr, &renderData.rdComputeSemaphore) != VK_SUCCESS ||
      vkCreateSemaphore(renderData.rdVkbDevice.device, &semaphoreInfo, nullptr, &renderData.rdGraphicSemaphore) != VK_SUCCESS ||
      vkCreateFence(renderData.rdVkbDevice.device, &fenceInfo, nullptr, &renderData.rdRenderFence) != VK_SUCCESS ||
      vkCreateFence(renderData.rdVkbDevice.device, &fenceInfo, nullptr, &renderData.rdComputeFence) != VK_SUCCESS) {
    Logger::log(1, "%s error: failed to init sync objects\n", __FUNCTION__);
    return false;
  }
  return resetPresentation(renderData);
}

bool SyncObjects::resetPresentation(VkRenderData& rd) {
  const auto device = rd.rdVkbDevice.device;
  std::vector<VkSemaphore> next(rd.rdSwapchainImages.size());
  const VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  for (auto& semaphore : next) {
    if (vkCreateSemaphore(device, &info, nullptr, &semaphore) != VK_SUCCESS) {
      for (auto made : next) if (made) vkDestroySemaphore(device, made, nullptr);
      Logger::log(1, "Vulkan: could not allocate swapchain-image presentation semaphores\n");
      return false;
    }
  }
  for (auto old : rd.rdPresentReady) vkDestroySemaphore(device, old, nullptr);
  rd.rdPresentReady.swap(next);
  return true;
}

void SyncObjects::cleanup(VkRenderData &renderData) {
  vkDestroySemaphore(renderData.rdVkbDevice.device, renderData.rdPresentSemaphore, nullptr);
  for (auto ready : renderData.rdPresentReady) vkDestroySemaphore(renderData.rdVkbDevice.device, ready, nullptr);
  renderData.rdPresentReady.clear();
  vkDestroySemaphore(renderData.rdVkbDevice.device, renderData.rdComputeSemaphore, nullptr);
  vkDestroySemaphore(renderData.rdVkbDevice.device, renderData.rdGraphicSemaphore, nullptr);
  vkDestroyFence(renderData.rdVkbDevice.device, renderData.rdRenderFence, nullptr);
  vkDestroyFence(renderData.rdVkbDevice.device, renderData.rdComputeFence, nullptr);
}
