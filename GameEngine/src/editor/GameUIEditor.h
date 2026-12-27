#pragma once
#include "../vulkan/GameUIRenderer.h"
#include <set>
struct ModelInstanceCamData;
namespace game_ui {
void DrawHierarchy(ModelInstanceCamData&, bool editing);
bool DrawInspector(ModelInstanceCamData&, bool editing);
class EditorAssets {
public:
  void Update(VkRenderData&, const ModelInstanceCamData&);
  void Clear(); // Call after the previous graphics frame, before ImGui shutdown.
  const GameUIRenderer& Assets() const { return mAssets; }
  VkDescriptorSet Descriptor(const VkTextureData&);
private:
  GameUIRenderer mAssets;
  std::filesystem::path mProject;
  std::set<std::pair<Kind, std::string>> mKeys;
  std::map<VkImageView, VkDescriptorSet> mDescriptors;
};
void DrawEditor(ModelInstanceCamData&, EditorAssets&);
}
