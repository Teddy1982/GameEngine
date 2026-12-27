#include "VkRenderer.h"
#include "LinePipeline.h"
#include "../tools/Logger.h"

#include <imgui.h>
#include <cstddef>
#include <cstring>
#include <type_traits>

bool VkRenderer::initScriptDebugBuffer() {
  VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  buffer.size = sizeof(VkLineVertex) * 2 * scripting::ScriptDebugDraw::MaxLines;
  buffer.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
  buffer.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  VmaAllocationCreateInfo allocation{};
  allocation.usage = VMA_MEMORY_USAGE_AUTO;
  allocation.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
  VmaAllocationInfo info{};
  if (vmaCreateBuffer(mRenderData.rdAllocator, &buffer, &allocation, &mScriptDebugBuffer, &mScriptDebugAllocation, &info) != VK_SUCCESS) {
    Logger::log(1, "Could not allocate script debug vertex buffer\n");
    return false;
  }
  mScriptDebugMapped = static_cast<VkLineVertex*>(info.pMappedData);
  return true;
}

bool VkRenderer::initScriptDebugPipelines(const std::string& vertex, const std::string& fragment) {
  const auto init = [&](VkPipeline& pipeline, bool depth) {
    return LinePipeline::init(mRenderData, mRenderData.rdLinePipelineLayout, pipeline, mRenderData.rdLineRenderpass,
        vertex, fragment, depth, true); // Do not write into scene depth.
  };
  return init(mScriptDebugDepthPipeline, true) && init(mScriptDebugOverlayPipeline, false);
}

void VkRenderer::drawScriptDebug(const scripting::ScriptDebugDraw::Batch& batch) {
  if (batch.lines.empty()) return;
  static_assert(std::is_trivially_copyable_v<VkLineVertex>);
  auto* bytes = reinterpret_cast<std::byte*>(mScriptDebugMapped);
  for (const auto& line : batch.lines) {
    const VkLineVertex pair[]{VkLineVertex(line.start, line.color), VkLineVertex(line.end, line.color)};
    std::memcpy(bytes, pair, sizeof(pair));
    bytes += sizeof(pair);
  }
  const auto count = static_cast<uint32_t>(2 * batch.lines.size());
  if (vmaFlushAllocation(mRenderData.rdAllocator, mScriptDebugAllocation, 0, sizeof(VkLineVertex) * count) != VK_SUCCESS) return;
  // The render fence was waited before these writes; submission makes host writes visible.
  const auto cmd = mRenderData.rdLineCommandBuffer;
  vkCmdSetLineWidth(cmd, 1.0f);
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, mRenderData.rdLinePipelineLayout,
      0, 1, &mRenderData.rdLineDescriptorSet, 0, nullptr);
  const VkDeviceSize offset = 0;
  vkCmdBindVertexBuffers(cmd, 0, 1, &mScriptDebugBuffer, &offset);
  const auto split = batch.depthTested * 2;
  if (split) {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, mScriptDebugDepthPipeline);
    vkCmdDraw(cmd, split, 1, 0, 0);
  }
  if (count > split) {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, mScriptDebugOverlayPipeline);
    vkCmdDraw(cmd, count - split, 1, split, 0);
  }
}

void VkRenderer::drawScriptDebugLabels(const scripting::ScriptDebugDraw::Batch& batch, VkRect2D viewport) {
  if (batch.labels.empty() || !viewport.extent.width || !viewport.extent.height) return;
  const auto scale = ImGui::GetIO().DisplayFramebufferScale;
  if (!(scale.x > 0 && scale.y > 0)) return;
  auto* mainViewport = ImGui::GetMainViewport();
  auto* list = ImGui::GetForegroundDrawList(mainViewport);
  const glm::vec2 minPixel(viewport.offset.x, viewport.offset.y);
  const auto maxPixel = minPixel + glm::vec2(viewport.extent.width, viewport.extent.height);
  const auto toUi = [&](glm::vec2 pixel) {
    return ImVec2(mainViewport->Pos.x + pixel.x / scale.x, mainViewport->Pos.y + pixel.y / scale.y);
  };
  list->PushClipRect(toUi(minPixel), toUi(maxPixel), true);
  for (const auto& label : batch.labels) {
    const auto pixel = mPlayCameras.WorldToScreen(label.position);
    if (!pixel || glm::any(glm::lessThan(*pixel, minPixel)) || glm::any(glm::greaterThanEqual(*pixel, maxPixel))) continue;
    const auto pos = toUi(*pixel);
    const auto color = ImGui::ColorConvertFloat4ToU32(ImVec4(label.color.r, label.color.g, label.color.b, 1));
    const auto* begin = label.text.data();
    const auto* end = begin + label.text.size();
    list->AddText(ImVec2(pos.x + 1, pos.y + 1), IM_COL32(0, 0, 0, 255), begin, end);
    list->AddText(pos, color, begin, end);
  }
  list->PopClipRect();
}

void VkRenderer::cleanupScriptDebug() {
  LinePipeline::cleanup(mRenderData, mScriptDebugDepthPipeline);
  LinePipeline::cleanup(mRenderData, mScriptDebugOverlayPipeline);
  if (mScriptDebugBuffer) vmaDestroyBuffer(mRenderData.rdAllocator, mScriptDebugBuffer, mScriptDebugAllocation);
  mScriptDebugBuffer = VK_NULL_HANDLE;
  mScriptDebugAllocation = nullptr;
  mScriptDebugMapped = nullptr;
}
