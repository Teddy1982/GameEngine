#pragma once

#include <array>
#include "ScriptTypes.h"

namespace scripting {

// Engine-side project policy. Rows store disabled object pairs; default allows
// all pairs, including same-layer pairs. The level is not a GameObject layer.
class LayerCollisionMatrix {
public:
  bool Allows(unsigned a, unsigned b) const noexcept {
    return a < MaxGameplayLayers && b < MaxGameplayLayers && !(mDisabled[a] & LayerBit(b));
  }
  LayerMask DisabledAgainst(unsigned layer) const noexcept {
    return layer < MaxGameplayLayers ? mDisabled[layer] : 0;
  }
  bool SetAllowed(unsigned a, unsigned b, bool allowed) noexcept {
    if (a >= MaxGameplayLayers || b >= MaxGameplayLayers) return false;
    if (allowed) {
      mDisabled[a] &= ~LayerBit(b);
      mDisabled[b] &= ~LayerBit(a);
    } else {
      mDisabled[a] |= LayerBit(b);
      mDisabled[b] |= LayerBit(a);
    }
    return true;
  }
private:
  std::array<LayerMask, MaxGameplayLayers> mDisabled{};
};

} // namespace scripting
