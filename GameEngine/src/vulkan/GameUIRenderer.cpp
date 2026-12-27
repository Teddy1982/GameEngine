#include "GameUIRenderer.h"
#include "Shader.h"
#include "VkRenderer.h"
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <iterator>
#include <fstream>
#include <memory>
#include <set>
#include <Windows.h>
#include <stb_image.h>
#include "../tools/PrefabAssets.h"
#include "../tools/Logger.h"
#include "../editor/User_interface_globals.h"
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "../../imgui/imstb_truetype.h"

namespace {
constexpr std::size_t MaxVertices = 65536 * 6; // Bounded rectangle/glyph budget.
}

bool GameUIRenderer::Init(VkRenderData& rd) {
  mRD = &rd;
  mDevice = rd.rdVkbDevice.device;
  mAllocator = rd.rdAllocator;
  const auto create = [&] {
    const VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::vec4)};
    VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout.setLayoutCount = 1; layout.pSetLayouts = &rd.rdAssimpTextureDescriptorLayout;
    layout.pushConstantRangeCount = 1;
    layout.pPushConstantRanges = &range;
    if (vkCreatePipelineLayout(mDevice, &layout, nullptr, &mLayout) != VK_SUCCESS) return false;

    auto vert = Shader::loadShader(mDevice, "shader/game_ui.vert.spv");
    auto frag = Shader::loadShader(mDevice, "shader/game_ui.frag.spv");
    VkResult result = VK_ERROR_INITIALIZATION_FAILED;
    if (vert && frag) {
      const VkPipelineShaderStageCreateInfo stages[]{
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vert, "main", nullptr},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, frag, "main", nullptr}
      };
      const VkVertexInputBindingDescription binding{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
      const VkVertexInputAttributeDescription attributes[]{
        {0, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, position)},
        {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Vertex, color)},
        {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, uv)}
      };
      VkPipelineVertexInputStateCreateInfo inputs{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
      inputs.vertexBindingDescriptionCount = 1; inputs.pVertexBindingDescriptions = &binding;
      inputs.vertexAttributeDescriptionCount = 3; inputs.pVertexAttributeDescriptions = attributes;
      VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
      assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
      VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
      viewport.viewportCount = viewport.scissorCount = 1;
      VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
      raster.polygonMode = VK_POLYGON_MODE_FILL; raster.cullMode = VK_CULL_MODE_NONE; raster.lineWidth = 1;
      VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
      samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
      VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
      VkPipelineColorBlendAttachmentState color{};
      color.blendEnable = VK_TRUE;
      color.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA; color.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
      color.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE; color.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
      color.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
      VkPipelineColorBlendStateCreateInfo blending{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
      blending.attachmentCount = 1; blending.pAttachments = &color;
      const VkDynamicState states[]{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
      VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
      dynamic.dynamicStateCount = 2; dynamic.pDynamicStates = states;
      VkGraphicsPipelineCreateInfo pipeline{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
      pipeline.stageCount = 2; pipeline.pStages = stages; pipeline.pVertexInputState = &inputs;
      pipeline.pInputAssemblyState = &assembly; pipeline.pViewportState = &viewport;
      pipeline.pRasterizationState = &raster; pipeline.pMultisampleState = &samples;
      pipeline.pDepthStencilState = &depth; pipeline.pColorBlendState = &blending; pipeline.pDynamicState = &dynamic;
      pipeline.layout = mLayout; pipeline.renderPass = rd.rdLineRenderpass;
      result = vkCreateGraphicsPipelines(mDevice, VK_NULL_HANDLE, 1, &pipeline, nullptr, &mPipeline);
    }
    Shader::cleanup(mDevice, frag);
    Shader::cleanup(mDevice, vert);
    return result == VK_SUCCESS;
  };
  const unsigned char white[]{255,255,255,255};
  if (!create() || !Texture::loadRGBA(rd, mWhite, white, 1, 1)) { Cleanup(); return false; }
  ResetUploadSlots(rd.rdSwapchainImages.size());
  mVertices.reserve(MaxVertices);
  return true;
}

void GameUIRenderer::Cleanup() noexcept {
  ClearAssets();
  if (mRD && mWhite.image) Texture::cleanup(*mRD, mWhite);
  if (mPipeline) vkDestroyPipeline(mDevice, mPipeline, nullptr);
  if (mLayout) vkDestroyPipelineLayout(mDevice, mLayout, nullptr);
  ResetUploadSlots(0);
  mPipeline = VK_NULL_HANDLE; mLayout = VK_NULL_HANDLE;
  mRD = nullptr;
}

void GameUIRenderer::ResetUploadSlots(std::size_t count) {
  for (auto& slot : mUploads) if (slot.buffer) vmaDestroyBuffer(mAllocator, slot.buffer, slot.allocation);
  mUploads.clear();
  mUploads.resize(count);
}

bool GameUIRenderer::EnsureUpload(UploadSlot& slot, VkDeviceSize bytes) {
  if (bytes <= slot.capacity) return true;
  UploadSlot replacement;
  replacement.capacity = std::max<VkDeviceSize>(65536, bytes);
  VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  buffer.size = replacement.capacity;
  buffer.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
  VmaAllocationCreateInfo allocation{};
  allocation.usage = VMA_MEMORY_USAGE_AUTO;
  allocation.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
  VmaAllocationInfo info{};
  if (vmaCreateBuffer(mAllocator, &buffer, &allocation, &replacement.buffer, &replacement.allocation, &info) != VK_SUCCESS) return false;
  replacement.mapped = info.pMappedData;
  if (slot.buffer) vmaDestroyBuffer(mAllocator, slot.buffer, slot.allocation);
  slot = replacement;
  return true;
}

void GameUIRenderer::Quad(game_ui::Rect rect, glm::vec4 color, VkDescriptorSet set, glm::vec2 uv0, glm::vec2 uv1) {
  if (mVertices.size() + 6 > MaxVertices) return;
  if (!set) set = mWhite.descriptorSet;
  if (rect.size.x <= 0 || rect.size.y <= 0 || color.a <= 0) return;
  const auto clipped = rect.Intersect(mClip);
  if (clipped.Empty()) return;
  const auto uvSpan = uv1 - uv0;
  uv1 = uv0 + uvSpan * ((clipped.origin + clipped.size - rect.origin) / rect.size);
  uv0 += uvSpan * ((clipped.origin - rect.origin) / rect.size);
  const auto a = clipped.origin, c = clipped.origin + clipped.size;
  const glm::vec2 b{c.x, a.y}, d{a.x, c.y};
  const glm::vec2 u{uv1.x, uv0.y}, v{uv0.x, uv1.y};
  const Vertex vertices[]{{a,color,uv0},{b,color,u},{c,color,uv1},{a,color,uv0},{c,color,uv1},{d,color,v}};
  if (mBatches.empty() || mBatches.back().set != set)
    mBatches.push_back({set, static_cast<uint32_t>(mVertices.size()), 0});
  mBatches.back().count += 6;
  mVertices.insert(mVertices.end(), std::begin(vertices), std::end(vertices));
}

void GameUIRenderer::Draw(VkCommandBuffer cmd, VkRect2D area, std::size_t slotIndex,
    const game_ui::Document& nodes, const game_ui::Pointer& pointer, const game_ui::Focus& focus,
    const game_ui::DropdownState& dropdown) {
  if (!mPipeline || slotIndex >= mUploads.size() || nodes.empty() || !area.extent.width || !area.extent.height) return;
  const game_ui::Rect viewport{{static_cast<float>(area.offset.x), static_cast<float>(area.offset.y)},
      {static_cast<float>(area.extent.width), static_cast<float>(area.extent.height)}};
  mVertices.clear();
  mBatches.clear();
  const PreviewQuad assetQuad = [this](auto bounds, auto color, const auto& texture, auto lo, auto hi) {
    Quad(bounds, color, texture.descriptorSet, lo, hi);
  };
  const auto layout = game_ui::Layout(nodes, viewport);
  for (const auto& element : layout) {
    if (element.VisibleBounds().Empty()) continue;
    mClip = element.clip;
    const auto& n = nodes[element.index];
    switch (n.kind) {
      case game_ui::Kind::Panel: Quad(element.bounds, n.color); break;
      case game_ui::Kind::ScrollView:
        Quad(element.bounds, n.color);
        for (auto axis : {game_ui::ScrollAxis::X, game_ui::ScrollAxis::Y}) {
          if (const auto thumb = game_ui::ScrollThumb(n, element, axis)) {
            const bool dragging = pointer.DraggedScroll() == n.id && pointer.DraggedAxis() == axis;
            Quad(*thumb, dragging ? glm::mix(n.fillColor, glm::vec4(1), 0.3f) : n.fillColor);
          }
        }
        break;
      case game_ui::Kind::Dropdown: {
        Quad(element.bounds, pointer.Hovered() == n.id ? n.hoverColor : n.color);
        auto label = element;
        label.bounds.size.x *= 0.88f;
        Text(n, label, assetQuad, {}, n.options[n.selectedOption]);
        const auto& r = element.bounds;
        Quad({r.origin + r.size * glm::vec2(0.90f, 0.47f), r.size * glm::vec2(0.06f, 0.06f)}, {1, 1, 1, 1});
        Quad({r.origin + r.size * glm::vec2(0.92f, 0.53f), r.size * glm::vec2(0.02f, 0.06f)}, {1, 1, 1, 1});
        break;
      }
      case game_ui::Kind::TextInput:
      case game_ui::Kind::Button: {
        const bool hover = pointer.Hovered() == n.id;
        Quad(element.bounds, hover ? (pointer.Pressed() == n.id ? n.pressColor : n.hoverColor) : n.color);
        TextOverlay overlay;
        if (n.kind == game_ui::Kind::TextInput && focus.Target() == n.id)
          overlay = [this](auto bounds, auto color) { Quad(bounds, color); };
        Text(n, element, assetQuad, overlay);
        break;
      }
      case game_ui::Kind::Checkbox: {
        const auto geometry = game_ui::LayoutCheckbox(element);
        const bool hover = pointer.Hovered() == n.id;
        Quad(geometry.box, hover ? (pointer.Pressed() == n.id ? n.pressColor : n.hoverColor) : n.color);
        if (n.checked) Quad(geometry.mark, n.fillColor);
        VisitPreview(n, element, assetQuad);
        break;
      }
      case game_ui::Kind::Slider: {
        const auto geometry = game_ui::LayoutSlider(n, element);
        Quad(geometry.track, n.color); Quad(geometry.fill, n.fillColor);
        Quad(geometry.thumb, pointer.Pressed() == n.id ? n.pressColor :
            pointer.Hovered() == n.id ? n.hoverColor : glm::vec4(0.75f, 0.75f, 0.75f, 1.f));
        break;
      }
      case game_ui::Kind::ProgressBar: {
        Quad(element.bounds, n.color);
        auto fill = element.bounds;
        fill.size.x *= n.value / n.maximum;
        Quad(fill, n.fillColor);
        break;
      }
      case game_ui::Kind::Text:
      case game_ui::Kind::Image: VisitPreview(n, element, assetQuad); break;
      default: break;
    }
    if (focus.Target() == n.id) {
      const auto& r = element.bounds;
      const float width = (std::min)({2.f, r.size.x * 0.5f, r.size.y * 0.5f});
      const glm::vec4 ring{1.f, 0.83f, 0.36f, 1.f};
      Quad({r.origin, {r.size.x, width}}, ring);
      Quad({r.origin + glm::vec2(0, r.size.y - width), {r.size.x, width}}, ring);
      Quad({r.origin + glm::vec2(0, width), {width, r.size.y - 2 * width}}, ring);
      Quad({r.origin + glm::vec2(r.size.x - width, width), {width, r.size.y - 2 * width}}, ring);
    }
  }
  mClip = viewport; // Dropdown lists are overlays, not part of the scrolled content.
  if (!dropdown.id.empty() && focus.Target() == dropdown.id) {
    if (const auto popup = game_ui::LayoutDropdown(nodes, layout, viewport, dropdown.id)) {
      const auto element = std::find_if(layout.begin(), layout.end(), [&](const auto& e) { return nodes[e.index].id == dropdown.id; });
      const auto& n = nodes[element->index];
      for (int i = 0; i < popup->count; ++i) {
        auto row = *element;
        row.bounds = popup->Row(i);
        Quad(row.bounds, dropdown.highlighted == i ? glm::vec4(0.19f, 0.42f, 0.72f, 1) : glm::vec4(0.12f, 0.15f, 0.20f, 1));
        Text(n, row, assetQuad, {}, n.options[i]);
      }
    }
  }
  if (mVertices.empty()) return;
  if (!mLoggedFirstDraw) {
    Logger::log(1, "Game UI: recording overlay (%zu vertices, %zu texture batches)\n", mVertices.size(), mBatches.size());
    mLoggedFirstDraw = true;
  }
  const auto bytes = mVertices.size() * sizeof(Vertex);
  auto& slot = mUploads[slotIndex];
  if (!EnsureUpload(slot, bytes)) return;
  std::memcpy(slot.mapped, mVertices.data(), bytes);
  if (vmaFlushAllocation(mAllocator, slot.allocation, 0, bytes) != VK_SUCCESS) return;
  const glm::vec4 bounds{viewport.origin, viewport.size};
  const VkDeviceSize offset = 0;
  const VkViewport vkViewport{viewport.origin.x, viewport.origin.y, viewport.size.x, viewport.size.y, 0, 1};
  vkCmdSetViewport(cmd, 0, 1, &vkViewport);
  vkCmdSetScissor(cmd, 0, 1, &area);
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, mPipeline);
  vkCmdPushConstants(cmd, mLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(bounds), &bounds);
  vkCmdBindVertexBuffers(cmd, 0, 1, &slot.buffer, &offset);
  for (const auto& batch : mBatches) {
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, mLayout, 0, 1, &batch.set, 0, nullptr);
    vkCmdDraw(cmd, batch.count, 1, batch.start, 0);
  }
}


// GLFW reports logical coordinates; the shared UI layout consumes framebuffer pixels.
glm::vec2 VkRenderer::gameUIPixel(double x, double y) const {
  int w, h, fw, fh;
  glfwGetWindowSize(mRenderData.rdWindow, &w, &h);
  glfwGetFramebufferSize(mRenderData.rdWindow, &fw, &fh);
  if (w <= 0 || h <= 0 || fw <= 0 || fh <= 0) return {-1, -1};
  return {static_cast<float>(x * fw / w), static_cast<float>(y * fh / h)};
}

void VkRenderer::cancelGameUIPointer() {
  mScriptRuntime.SampleUIPointer({});
  mGameUIPointer.Reset();
  mGameUIFocus.Reset();
  mGameUIDropdown.Reset();
  mGameUIPointerViewport = {};
  mGameUIPointerLayout.clear();
}

bool VkRenderer::gameUIMouseAvailable() const {
  return glfwGetWindowAttrib(mRenderData.rdWindow, GLFW_FOCUSED) &&
      !glfwGetWindowAttrib(mRenderData.rdWindow, GLFW_ICONIFIED);
}

void VkRenderer::applyGameUIScrollDrag(const game_ui::PointerResult& result) {
  if (!result.scroll) return;
  auto& node = mPlayGameUI[result.scroll->index];
  (result.scroll->axis == game_ui::ScrollAxis::X ? node.scrollX : node.scrollY) = result.scroll->offset;
  mGameUIPointerLayout = game_ui::Layout(mPlayGameUI, mGameUIPointerViewport);
  mGameUIFocus.Revalidate(mPlayGameUI, mGameUIPointerLayout, mGameUIPointerViewport);
}

void VkRenderer::updateGameUIPointer(VkRect2D area, bool playing) {
  if (!playing) return;
  mGameUIPointerViewport = {{static_cast<float>(area.offset.x), static_cast<float>(area.offset.y)},
      {static_cast<float>(area.extent.width), static_cast<float>(area.extent.height)}};
  const bool focused = gameUIMouseAvailable();
  if (!focused) { mGameUIPointer.Reset(); mGameUIFocus.Reset(); }
  mGameUIPointerLayout = game_ui::Layout(mPlayGameUI, mGameUIPointerViewport);
  mGameUIFocus.Revalidate(mPlayGameUI, mGameUIPointerLayout, mGameUIPointerViewport);
  if (!mGameUIDropdown.id.empty() && (mGameUIFocus.Target() != mGameUIDropdown.id ||
      !game_ui::LayoutDropdown(mPlayGameUI, mGameUIPointerLayout, mGameUIPointerViewport, mGameUIDropdown.id)))
    mGameUIDropdown.Reset();
  const bool cursor = mGameUICapturedButtons || game_ui::TopModal(mPlayGameUI, mGameUIPointerLayout) || std::any_of(mGameUIPointerLayout.begin(), mGameUIPointerLayout.end(),
      [&](const auto& e) { return e.enabled && !e.VisibleBounds().Empty() && (game_ui::IsPointerControl(mPlayGameUI[e.index].kind) ||
          mPlayGameUI[e.index].kind == game_ui::Kind::ScrollView); });
  if (cursor != mGameUICursor) {
    mGameUICursor = cursor;
    mHaveScriptMouse = false;
    checkMouseEnable();
  }
  if (!mGameUIDropdown.id.empty()) {
    mGameUIPointer.ClearHover();
  } else if (focused && cursor) {
    double x, y;
    glfwGetCursorPos(mRenderData.rdWindow, &x, &y);
    const auto result = mGameUIPointer.Update(mPlayGameUI, mGameUIPointerLayout, mGameUIPointerViewport, gameUIPixel(x, y), false, false);
    if (result.slider) mScriptRuntime.QueueUISliderSample(result.slider->id, result.slider->fraction);
    applyGameUIScrollDrag(result);
  } else {
    mGameUIPointer.ClearHover();
  }
  mScriptRuntime.SampleUIPointer(mGameUIPointer.Hovered());
}

bool VkRenderer::gameUIMouseButton(int button, int action) {
  if (mRenderData.rdApplicationMode != appMode::play || button < 0 || button > GLFW_MOUSE_BUTTON_LAST ||
      (action != GLFW_PRESS && action != GLFW_RELEASE)) return false;
  if (!gameUIMouseAvailable()) return true; // GLFW synthesizes releases on focus loss.
  const unsigned bit = 1u << button;
  const bool left = button == GLFW_MOUSE_BUTTON_LEFT;
  if (!mGameUIDropdown.id.empty()) {
    const auto layout = game_ui::Layout(mPlayGameUI, mGameUIPointerViewport);
    const auto popup = game_ui::LayoutDropdown(mPlayGameUI, layout, mGameUIPointerViewport, mGameUIDropdown.id);
    if (mGameUIFocus.Target() != mGameUIDropdown.id || !popup) mGameUIDropdown.Reset();
    else {
      double x, y;
      glfwGetCursorPos(mRenderData.rdWindow, &x, &y);
      const auto option = popup->Hit(gameUIPixel(x, y));
      if (action == GLFW_PRESS) {
        mGameUICapturedButtons |= bit;
        if (left && option) { mGameUIDropdown.pressed = option; mGameUIDropdown.highlighted = *option; }
        else if (!option) mGameUIDropdown.Reset();
        return true;
      }
      if (!(mGameUICapturedButtons & bit)) return false;
      mGameUICapturedButtons &= ~bit;
      if (left && mGameUIDropdown.pressed) {
        if (option && mGameUIDropdown.pressed == option) {
          mScriptRuntime.QueueUIDropdownOption(mGameUIDropdown.id, *option);
          mGameUIDropdown.Reset();
        } else mGameUIDropdown.pressed.reset();
      }
      return true;
    }
  }
  const auto updateLeft = [&](bool pressed, bool released) {
    mGameUIPointerLayout = game_ui::Layout(mPlayGameUI, mGameUIPointerViewport);
    double x, y;
    glfwGetCursorPos(mRenderData.rdWindow, &x, &y);
    const auto result = mGameUIPointer.Update(mPlayGameUI, mGameUIPointerLayout, mGameUIPointerViewport,
        gameUIPixel(x, y), pressed, released);
    if (result.slider) mScriptRuntime.QueueUISliderSample(result.slider->id, result.slider->fraction);
    applyGameUIScrollDrag(result);
    if (pressed && mGameUIPointer.DraggedScroll().empty() && !mGameUIFocus.Select(mPlayGameUI, mGameUIPointerLayout,
        mGameUIPointerViewport, mGameUIPointer.Pressed())) mGameUIFocus.Reset();
    return result;
  };
  if (action == GLFW_RELEASE) {
    // Route the release to the owner of the press, even if a modal appeared or the layout was invalidated.
    if (!(mGameUICapturedButtons & bit)) return false;
    mGameUICapturedButtons &= ~bit;
    if (left) {
      const auto result = updateLeft(false, true);
      if (!result.clicked.empty() && !openGameUIDropdown(result.clicked)) mScriptRuntime.QueueUIActivation(result.clicked);
    }
    return true;
  }
  if (!mGameUICursor) return false;
  const bool consumed = mGameUIPointerViewport.size.x <= 0 || (left ? updateLeft(true, false).consumed :
      game_ui::TopModal(mPlayGameUI, mGameUIPointerLayout).has_value());
  if (consumed) mGameUICapturedButtons |= bit;
  return consumed;
}

bool VkRenderer::openGameUIDropdown(std::string_view id) {
  const auto layout = game_ui::Layout(mPlayGameUI, mGameUIPointerViewport);
  if (!game_ui::LayoutDropdown(mPlayGameUI, layout, mGameUIPointerViewport, id) ||
      !mGameUIFocus.Select(mPlayGameUI, layout, mGameUIPointerViewport, id)) return false;
  const auto it = std::find_if(mPlayGameUI.begin(), mPlayGameUI.end(), [&](const auto& n) { return n.id == id; });
  mGameUIDropdown = {std::string(id), it->selectedOption};
  return true;
}

bool VkRenderer::gameUIOwnsKey(int key) const {
  return key >= 0 && key <= GLFW_KEY_LAST && mGameUICapturedKeys.test(key);
}

std::string_view VkRenderer::focusedGameUITextInput() const {
  const auto& target = mGameUIFocus.Target();
  if (target.empty()) return {};
  const auto it = std::find_if(mPlayGameUI.begin(), mPlayGameUI.end(), [&](const auto& n) { return n.id == target; });
  return it != mPlayGameUI.end() && it->kind == game_ui::Kind::TextInput ? std::string_view(target) : std::string_view{};
}

void VkRenderer::handleCharacter(char32_t codepoint) {
  if (mRenderData.rdApplicationMode != appMode::play || rebindContext.awaitingKey || !gameUIMouseAvailable() ||
      mGameUIFocus.Target().empty()) return;
  mGameUIFocus.Revalidate(mPlayGameUI, game_ui::Layout(mPlayGameUI, mGameUIPointerViewport), mGameUIPointerViewport);
  if (const auto target = focusedGameUITextInput(); !target.empty())
    mScriptRuntime.QueueUITextAction(target, scripting::ScriptRuntime::UITextAction::Append, codepoint);
}

bool VkRenderer::gameUIKey(int key, int action, int mods) {
  if (mRenderData.rdApplicationMode != appMode::play) return false;
  if (gameUIOwnsKey(key)) {
    // Ownership follows the physical press, even if the UI disappears before release.
    if (action == GLFW_RELEASE) mGameUICapturedKeys.reset(key);
    return true;
  }
  if (!gameUIMouseAvailable()) return true; // Ignore synthetic key releases after focus loss.
  if (action != GLFW_PRESS) return false;
  if (!mGameUIDropdown.id.empty()) {
    const auto layout = game_ui::Layout(mPlayGameUI, mGameUIPointerViewport);
    const auto popup = game_ui::LayoutDropdown(mPlayGameUI, layout, mGameUIPointerViewport, mGameUIDropdown.id);
    if (mGameUIFocus.Target() != mGameUIDropdown.id || !popup) mGameUIDropdown.Reset();
    else if (key == GLFW_KEY_ESCAPE || (isScriptActionKey(key) && (key == GLFW_KEY_UP || key == GLFW_KEY_DOWN ||
        key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER || key == GLFW_KEY_SPACE || key == GLFW_KEY_TAB))) {
      if (key == GLFW_KEY_UP || key == GLFW_KEY_DOWN)
        mGameUIDropdown.highlighted = (mGameUIDropdown.highlighted + (key == GLFW_KEY_UP ? -1 : 1) + popup->count) % popup->count;
      else {
        if (key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER || key == GLFW_KEY_SPACE)
          mScriptRuntime.QueueUIDropdownOption(mGameUIDropdown.id, mGameUIDropdown.highlighted);
        mGameUIDropdown.Reset();
        if (key == GLFW_KEY_TAB)
          mGameUIFocus.Traverse(mPlayGameUI, layout, mGameUIPointerViewport, (mods & GLFW_MOD_SHIFT) != 0);
      }
      mGameUICapturedKeys.set(key);
      return true;
    }
  }
  if (!isScriptActionKey(key)) return false;
  // GLFW reports printable keys separately from their layout-dependent character callbacks.
  const bool printable = (key >= GLFW_KEY_SPACE && key <= GLFW_KEY_WORLD_2) ||
      (key >= GLFW_KEY_KP_0 && key <= GLFW_KEY_KP_ADD) || key == GLFW_KEY_KP_EQUAL;
  const bool enter = key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER;
  using Action = scripting::ScriptRuntime::UITextAction;
  std::optional<Action> textAction;
  switch (key) {
    case GLFW_KEY_ENTER: case GLFW_KEY_KP_ENTER: textAction = Action::Submit; break;
    case GLFW_KEY_BACKSPACE: textAction = Action::Backspace; break;
    case GLFW_KEY_DELETE: textAction = Action::Delete; break;
    case GLFW_KEY_LEFT: textAction = Action::Left; break;
    case GLFW_KEY_RIGHT: textAction = Action::Right; break;
    case GLFW_KEY_HOME: textAction = Action::Home; break;
    case GLFW_KEY_END: textAction = Action::End; break;
  }
  if (key != GLFW_KEY_TAB && !enter && key != GLFW_KEY_SPACE && key != GLFW_KEY_LEFT && key != GLFW_KEY_RIGHT &&
      (!(printable || textAction) || focusedGameUITextInput().empty())) return false;
  // Scripts may have changed a panel since the last frame. Do not navigate stale geometry.
  const auto layout = game_ui::Layout(mPlayGameUI, mGameUIPointerViewport);
  mGameUIFocus.Revalidate(mPlayGameUI, layout, mGameUIPointerViewport);
  // AltGr may report Ctrl+Alt; still capture printable keys when editing text.
  if ((mods & (GLFW_MOD_CONTROL | GLFW_MOD_ALT | GLFW_MOD_SUPER)) &&
      !(printable && !focusedGameUITextInput().empty())) return false;
  if (key == GLFW_KEY_TAB) {
    if (!mGameUIFocus.Traverse(mPlayGameUI, layout, mGameUIPointerViewport, (mods & GLFW_MOD_SHIFT) != 0)) return false;
  } else if (const auto target = focusedGameUITextInput(); !target.empty() && (printable || textAction)) {
    // Do not interpret AltGr (Ctrl+Alt) as a clipboard shortcut.
    if ((mods & (GLFW_MOD_CONTROL | GLFW_MOD_ALT | GLFW_MOD_SUPER)) == GLFW_MOD_CONTROL) {
      if (key == GLFW_KEY_A) textAction = Action::SelectAll;
      else if (key == GLFW_KEY_C) textAction = Action::Copy;
      else if (key == GLFW_KEY_X) textAction = Action::Cut;
      else if (key == GLFW_KEY_V) textAction = Action::Paste;
    }
    if (textAction) mScriptRuntime.QueueUITextAction(target, *textAction, 0, (mods & GLFW_MOD_SHIFT) != 0);
  } else if (key != GLFW_KEY_SPACE && !enter && key != GLFW_KEY_LEFT && key != GLFW_KEY_RIGHT) return false;
  else if (!activateGameUIFocus(key == GLFW_KEY_LEFT || key == GLFW_KEY_RIGHT
      ? std::optional<bool>(key == GLFW_KEY_RIGHT) : std::nullopt)) return false;
  mGameUICapturedKeys.set(key);
  return true;
}

bool VkRenderer::activateGameUIFocus(std::optional<bool> sliderIncrease) {
  const auto& target = mGameUIFocus.Target();
  if (target.empty() || mGameUIPointer.Captured()) return false;
  const auto it = std::find_if(mPlayGameUI.begin(), mPlayGameUI.end(), [&](const auto& n) { return n.id == target; });
  if (it == mPlayGameUI.end()) return false;
  if (sliderIncrease) {
    if (it->kind != game_ui::Kind::Slider) return false;
    mScriptRuntime.QueueUISliderStep(target, *sliderIncrease);
  } else {
    if (it->kind == game_ui::Kind::Dropdown) return openGameUIDropdown(target);
    if (!game_ui::IsClickable(it->kind)) return false;
    mScriptRuntime.QueueUIActivation(target);
  }
  return true;
}

void VkRenderer::routeGameUIGamepads(scripting::InputDevices& devices) {
  constexpr std::array buttons{GLFW_GAMEPAD_BUTTON_DPAD_UP, GLFW_GAMEPAD_BUTTON_DPAD_DOWN,
      GLFW_GAMEPAD_BUTTON_DPAD_LEFT, GLFW_GAMEPAD_BUTTON_DPAD_RIGHT, GLFW_GAMEPAD_BUTTON_A};
  static_assert(buttons.size() == game_ui::PadButtons{}.size());
  using B = game_ui::PadButton;
  // Do not rebuild UI layout when no relevant controller button is held.
  std::optional<std::vector<game_ui::Element>> layout;
  bool modal = false;
  game_ui::PadButtons command;
  for (std::size_t i = 0; i < devices.pads.size(); ++i) {
    auto& pad = devices.pads[i];
    game_ui::PadButtons down;
    for (std::size_t b = 0; b < buttons.size(); ++b) down[b] = pad.buttons[buttons[b]];
    if (pad.connected && down.any() && !layout) {
      layout = game_ui::Layout(mPlayGameUI, mGameUIPointerViewport);
      modal = game_ui::TopModal(mPlayGameUI, *layout).has_value();
    }
    const auto pressed = mGameUIPads[i].Sample(pad.connected, down, modal);
    const auto owned = mGameUIPads[i].Owned();
    for (std::size_t b = 0; b < buttons.size(); ++b) if (owned[b]) pad.buttons.reset(buttons[b]);
    if (command.none() && pressed.any()) command = pressed; // Lowest responding pad wins this sample.
  }
  if (command.none() || mGameUIPointer.Captured()) return;
  const auto pressed = [&](B b) { return command.test(static_cast<std::size_t>(b)); };
  mGameUIFocus.Revalidate(mPlayGameUI, *layout, mGameUIPointerViewport);
  if (!mGameUIDropdown.id.empty()) {
    const auto popup = game_ui::LayoutDropdown(mPlayGameUI, *layout, mGameUIPointerViewport, mGameUIDropdown.id);
    if (!popup || mGameUIFocus.Target() != mGameUIDropdown.id) mGameUIDropdown.Reset();
    else {
      if (pressed(B::Up) || pressed(B::Down))
        mGameUIDropdown.highlighted = (mGameUIDropdown.highlighted + (pressed(B::Up) ? -1 : 1) + popup->count) % popup->count;
      else if (pressed(B::Confirm)) {
        mScriptRuntime.QueueUIDropdownOption(mGameUIDropdown.id, mGameUIDropdown.highlighted);
        mGameUIDropdown.Reset();
      }
      return;
    }
  }
  // One operation per sample, prioritizing navigation over confirmation.
  if (pressed(B::Up) || pressed(B::Down))
    mGameUIFocus.Traverse(mPlayGameUI, *layout, mGameUIPointerViewport, pressed(B::Up));
  else if (mGameUIFocus.Target().empty())
    mGameUIFocus.Traverse(mPlayGameUI, *layout, mGameUIPointerViewport, false);
  else if (pressed(B::Left) || pressed(B::Right))
    activateGameUIFocus(!pressed(B::Left));
  else if (pressed(B::Confirm)) activateGameUIFocus(std::nullopt);
}

bool VkRenderer::gameUIBlocksScroll(double horizontalSteps, double verticalSteps) {
  if (mRenderData.rdApplicationMode != appMode::play) return false;
  if (!gameUIMouseAvailable()) return true;
  if (!mGameUICursor) return false;
  if (!mGameUIDropdown.id.empty() || mGameUICapturedButtons || mGameUIPointerViewport.size.x <= 0) return true;
  double x, y;
  glfwGetCursorPos(mRenderData.rdWindow, &x, &y);
  const auto point = gameUIPixel(x, y);
  mGameUIPointerLayout = game_ui::Layout(mPlayGameUI, mGameUIPointerViewport);
  if (game_ui::ScrollAt(mPlayGameUI, mGameUIPointerLayout, point, verticalSteps, horizontalSteps)) {
    // Subsequent GLFW events in the same poll must hit the new geometry.
    mGameUIPointerLayout = game_ui::Layout(mPlayGameUI, mGameUIPointerViewport);
    mGameUIFocus.Revalidate(mPlayGameUI, mGameUIPointerLayout, mGameUIPointerViewport);
    return true;
  }
  if (game_ui::TopModal(mPlayGameUI, mGameUIPointerLayout)) return true;
  mGameUIPointer.Update(mPlayGameUI, mGameUIPointerLayout, mGameUIPointerViewport, point, false, false);
  return !mGameUIPointer.Hovered().empty();
}

void GameUIRenderer::ClearAssets() noexcept {
  if (!mRD) return;
  for (auto& [key, texture] : mImages) Texture::cleanup(*mRD, texture);
  for (auto& [key, font] : mFonts) Texture::cleanup(*mRD, font.texture);
  mImages.clear(); mFonts.clear();
}

bool GameUIRenderer::LoadFont(Font& font, const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary | std::ios::ate);
  const auto size = input.tellg();
  if (size < 12 || size > 8 * 1024 * 1024) return false;
  std::vector<unsigned char> data(static_cast<std::size_t>(size));
  if (!input.seekg(0).read(reinterpret_cast<char*>(data.data()), size)) return false;
  // stb_truetype assumes trusted fonts. Reject unsupported containers and obviously invalid tables.
  if (data[0] != 0 || data[1] != 1 || data[2] != 0 || data[3] != 0) return false;
  const auto be32 = [&](std::size_t i) {
    return uint32_t(data[i]) << 24 | uint32_t(data[i+1]) << 16 | uint32_t(data[i+2]) << 8 | data[i+3];
  };
  const auto tables = (unsigned(data[4]) << 8) | data[5];
  if (tables == 0 || 12 + tables * 16 > data.size()) return false;
  for (unsigned i = 12; i < 12 + tables * 16; i += 16) {
    const auto offset = be32(i+8), length = be32(i+12);
    if (offset > data.size() || length > data.size() - offset) return false;
  }
  stbtt_fontinfo info{};
  if (!stbtt_InitFont(&info, data.data(), 0)) return false;
  constexpr int extent = 1024;
  std::vector<unsigned char> alpha(extent * extent);
  std::array<stbtt_bakedchar, 224> glyphs{};
  if (stbtt_BakeFontBitmap(data.data(), 0, 40, alpha.data(), extent, extent, 32, int(glyphs.size()), glyphs.data()) <= 0) return false;
  int ascent, descent, gap;
  stbtt_GetFontVMetrics(&info, &ascent, &descent, &gap);
  font.baseline = ascent * stbtt_ScaleForPixelHeight(&info, 40);
  for (std::size_t i = 0; i < glyphs.size(); ++i) {
    const auto& g = glyphs[i];
    font.glyphs[i] = {{float(g.x0)/extent,float(g.y0)/extent}, {float(g.x1)/extent,float(g.y1)/extent},
        {g.xoff,g.yoff}, {float(g.x1-g.x0),float(g.y1-g.y0)}, g.xadvance};
  }
  std::vector<unsigned char> rgba(alpha.size() * 4, 255);
  for (std::size_t i = 0; i < alpha.size(); ++i) rgba[i*4+3] = alpha[i];
  return Texture::loadRGBA(*mRD, font.texture, rgba.data(), extent, extent);
}

void GameUIRenderer::PrepareAssets(VkRenderData& rd, const std::filesystem::path& project,
    const std::vector<const game_ui::Document*>& documents) {
  if (vkQueueWaitIdle(rd.rdGraphicsQueue) != VK_SUCCESS) return;
  mRD = &rd;
  ClearAssets();
  mLoggedFirstDraw = false;
  std::set<std::string> images, fonts;
  bool text = false;
  for (const auto* doc : documents) for (const auto& n : *doc) {
    if (!n.image.empty() && n.kind == game_ui::Kind::Image && images.size() < 32) images.insert(n.image);
    if (game_ui::UsesFont(n.kind)) {
      text = true;
      if (!n.font.empty() && fonts.size() < 8) fonts.insert(n.font);
    }
  }
  // Default font comes from Windows; do not redistribute system fonts in assets.
  if (text) {
    wchar_t windows[MAX_PATH]{};
    const auto count = GetWindowsDirectoryW(windows, MAX_PATH);
    if (count && count < MAX_PATH) {
      auto& font = mFonts[""];
      if (!LoadFont(font, std::filesystem::path(windows) / L"Fonts" / L"segoeui.ttf")) mFonts.erase("");
    }
  }
  for (const auto& key : fonts) {
    const auto path = prefab::ResolveAsset(project, key);
    if (!path || path->extension() != L".ttf" || !LoadFont(mFonts[key], *path)) {
      mFonts.erase(key); Logger::log(1, "Game UI: unavailable font '%s'\n", key.c_str());
    }
  }
  std::size_t remainingPixels = 16 * 1024 * 1024;
  for (const auto& key : images) {
    const auto path = prefab::ResolveAsset(project, key);
    if (!path) continue;
    std::ifstream stream(*path, std::ios::binary | std::ios::ate);
    const auto length = stream.tellg();
    if (length <= 0 || length > 16 * 1024 * 1024) continue;
    std::vector<unsigned char> bytes(static_cast<std::size_t>(length));
    if (!stream.seekg(0).read(reinterpret_cast<char*>(bytes.data()), length)) continue;
    int w, h, channels;
    if (!stbi_info_from_memory(bytes.data(), int(bytes.size()), &w, &h, &channels) || w < 1 || h < 1 || w > 2048 || h > 2048) continue;
    const auto pixelsNeeded = std::size_t(w) * h;
    if (pixelsNeeded > remainingPixels) continue;
    stbi_set_flip_vertically_on_load(false);
    std::unique_ptr<unsigned char, decltype(&stbi_image_free)> pixels(
        stbi_load_from_memory(bytes.data(), int(bytes.size()), &w, &h, &channels, 4), stbi_image_free);
    if (!pixels || !Texture::loadRGBA(*mRD, mImages[key], pixels.get(), w, h)) mImages.erase(key);
    else remainingPixels -= pixelsNeeded;
  }
}

void GameUIRenderer::VisitPreview(const game_ui::Node& node, const game_ui::Element& element,
    const PreviewQuad& emit) const {
  if (node.kind == game_ui::Kind::Image) {
    if (const auto it = mImages.find(node.image); it != mImages.end())
      emit(element.bounds, node.color, it->second, {0, 0}, {1, 1});
  } else if (node.kind == game_ui::Kind::Dropdown) {
    Text(node, element, emit, {}, node.options[node.selectedOption]);
  } else if (game_ui::HasText(node.kind)) {
    Text(node, element, emit);
  }
}

void GameUIRenderer::Text(const game_ui::Node& node, const game_ui::Element& element,
    const PreviewQuad& emit, const TextOverlay& overlay, std::optional<std::string_view> label) const {
  const auto text = label.value_or(node.text);
  auto it = mFonts.find(node.font);
  if (it == mFonts.end()) it = mFonts.find("");
  if (it == mFonts.end()) return;
  const auto& font = it->second;
  const auto scale = element.pixelScale * (node.fontSize / 40.0f);
  auto pos = element.bounds.origin + glm::vec2(0, font.baseline * scale.y);
  const bool input = node.kind == game_ui::Kind::TextInput;
  if (node.kind == game_ui::Kind::Button || input || label) pos += element.pixelScale * 4.0f;
  if (node.kind == game_ui::Kind::Checkbox) {
    pos.x = game_ui::LayoutCheckbox(element).labelX;
    pos.y += (std::max)(0.f, (element.bounds.size.y - node.fontSize * element.pixelScale.y) * 0.5f);
  }
  const auto start = pos.x;
  const auto max = element.bounds.origin + element.bounds.size - (input ? element.pixelScale * 4.0f : glm::vec2(0));
  const auto glyphCode = [&](std::size_t& i) {
    auto code = static_cast<unsigned char>(text[i]);
    if (code >= 128) {
      const unsigned first = code;
      if ((first == 0xc2 || first == 0xc3) && i + 1 < text.size() &&
          (static_cast<unsigned char>(text[i+1]) & 0xc0) == 0x80)
        code = static_cast<unsigned char>(((first & 0x1f) << 6) | (static_cast<unsigned char>(text[++i]) & 63));
      else {
        code = '?';
        while (i + 1 < text.size() && (static_cast<unsigned char>(text[i+1]) & 0xc0) == 0x80) ++i;
      }
    }
    return code;
  };
  std::size_t begin = 0;
  const auto caret = overlay ? (std::min)(node.textSelection.caret.value_or(text.size()), text.size()) : text.size();
  const auto selected = overlay ? game_ui::SelectedInputText(node.text, node.textSelection) : std::string_view{};
  const auto selectionStart = selected.empty() ? text.size() : static_cast<std::size_t>(selected.data() - node.text.data());
  const float caretWidth = (std::max)(1.f, element.pixelScale.x * 2.f);
  if (input) {
    // Keep the current insertion point visible. Start on a whole glyph boundary.
    float width = 0;
    for (std::size_t i = 0; i < caret; ++i) width += font.glyphs[glyphCode(i) - 32].advance * scale.x;
    const float available = max.x - start - caretWidth;
    while (width > available && begin < caret) {
      width -= font.glyphs[glyphCode(begin) - 32].advance * scale.x;
      ++begin;
    }
  }
  const float top = element.bounds.origin.y + element.pixelScale.y * 4.f;
  const float height = (std::min)(node.fontSize * element.pixelScale.y, max.y - top);
  std::optional<float> caretX;
  for (auto i = begin; i < text.size(); ++i) {
    if (i == caret) caretX = pos.x;
    if (input && pos.x >= max.x) break;
    const bool highlight = i >= selectionStart && i < selectionStart + selected.size();
    const auto code = glyphCode(i);
    if (code == '\n') { pos.x = start; pos.y += node.fontSize * element.pixelScale.y; continue; }
    if (code < 32) continue;
    const auto& glyph = font.glyphs[code - 32];
    const auto at = pos + glyph.offset * scale;
    const auto size = glyph.size * scale;
    const auto glyphStart = pos.x;
    pos.x += glyph.advance * scale.x;
    if (highlight && height > 0)
      overlay({{glyphStart, top}, {(std::min)(pos.x, max.x) - glyphStart, height}}, {0.19f, 0.42f, 0.72f, 1});
    if (at.x + size.x > max.x || at.y + size.y > max.y) continue;
    if (size.x > 0 && size.y > 0) emit({at,size}, (input || label || game_ui::IsClickable(node.kind)) ? glm::vec4(1) : node.color,
        font.texture, glyph.lo, glyph.hi);
  }
  if (caret == text.size()) caretX = pos.x;
  if (overlay && caretX && height > 0 && *caretX + caretWidth <= max.x)
    overlay({{*caretX, top}, {caretWidth, height}}, {1, 0.8f, 0.3f, 1});
}
