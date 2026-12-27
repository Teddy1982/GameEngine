#pragma once

#include "../ui/GameUI.h"
#include <vulkan/vulkan.h>
#include <vk_mem_alloc.h>
#include <vector>
#include <array>
#include <filesystem>
#include <map>
#include <functional>
#include "Texture.h"

struct VkRenderData;
class GameUIRenderer {
public:
  GameUIRenderer() = default;
  GameUIRenderer(const GameUIRenderer&) = delete;
  GameUIRenderer& operator=(const GameUIRenderer&) = delete;
  bool Init(VkRenderData&);
  void Cleanup() noexcept;
  void PrepareAssets(VkRenderData&, const std::filesystem::path&, const std::vector<const game_ui::Document*>&);
  using PreviewQuad = std::function<void(game_ui::Rect, glm::vec4, const VkTextureData&, glm::vec2, glm::vec2)>;
  // CPU geometry only. The editor owns its backend descriptors and samples the same assets as Play.
  void VisitPreview(const game_ui::Node&, const game_ui::Element&, const PreviewQuad&) const;
  bool HasImage(std::string_view key) const { return mImages.contains(key); }
  void ClearAssets() noexcept;
  ~GameUIRenderer() { Cleanup(); }
  // Resize only after device idle; record only once per slot before its owning fence signals.
  void ResetUploadSlots(std::size_t count);
  void Draw(VkCommandBuffer, VkRect2D, std::size_t slot, const game_ui::Document&, const game_ui::Pointer&, const game_ui::Focus&, const game_ui::DropdownState&);
private:
  struct Vertex { glm::vec2 position; glm::vec4 color; glm::vec2 uv; };
  struct Batch { VkDescriptorSet set; uint32_t start, count; };
  struct Glyph { glm::vec2 lo, hi, offset, size; float advance; };
  struct Font { VkTextureData texture; std::array<Glyph, 224> glyphs; float baseline; };
  void Quad(game_ui::Rect, glm::vec4, VkDescriptorSet = {}, glm::vec2 uv0 = {0,0}, glm::vec2 uv1 = {1,1});
  using TextOverlay = std::function<void(game_ui::Rect, glm::vec4)>;
  void Text(const game_ui::Node&, const game_ui::Element&, const PreviewQuad&, const TextOverlay& overlay = {}, std::optional<std::string_view> label = {}) const;
  bool LoadFont(Font&, const std::filesystem::path&);
  bool mLoggedFirstDraw = false;
  VkRenderData* mRD = nullptr;
  VkTextureData mWhite;
  std::map<std::string, VkTextureData, std::less<>> mImages;
  std::map<std::string, Font, std::less<>> mFonts;
  std::vector<Batch> mBatches;
  game_ui::Rect mClip; // CPU geometry clipping for the current overlay element.
  VkDevice mDevice = VK_NULL_HANDLE;
  VmaAllocator mAllocator = VK_NULL_HANDLE;
  VkPipelineLayout mLayout = VK_NULL_HANDLE;
  VkPipeline mPipeline = VK_NULL_HANDLE;
  struct UploadSlot { VkBuffer buffer{}; VmaAllocation allocation{}; void* mapped{}; VkDeviceSize capacity{}; };
  bool EnsureUpload(UploadSlot&, VkDeviceSize bytes);
  std::vector<UploadSlot> mUploads;
  std::vector<Vertex> mVertices;
};
