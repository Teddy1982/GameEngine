#pragma once

#include <cstdint>
#include <vector>

#include "../scripting/ScriptTypes.h"

constexpr bool playModelVisible(bool instanceVisible, unsigned layer, scripting::LayerMask cameraMask) {
  return instanceVisible && (cameraMask & scripting::LayerBit(layer)) != 0;
}

struct InstanceDrawRange {
  std::uint32_t firstInstance;
  std::uint32_t instanceCount;
  bool operator==(const InstanceDrawRange&) const = default;
};

// Coalesce visible slots without compacting the world, skinning, or morph buffers.
// The output can reuse its storage across models.
template <class IsVisible>
void collectVisibleInstanceRanges(std::uint32_t count, IsVisible isVisible, std::vector<InstanceDrawRange>& ranges) {
  ranges.clear();
  for (std::uint32_t i = 0; i < count; ++i) {
    if (!isVisible(i)) continue;
    if (!ranges.empty() && ranges.back().firstInstance + ranges.back().instanceCount == i)
      ++ranges.back().instanceCount;
    else
      ranges.push_back({i, 1});
  }
}
