#pragma once

#include <span>
#include "ScriptTypes.h"

namespace scripting {
// Value-only scene batch. No script-owned storage is retained.
class ScriptDebugDraw {
public:
  struct Line { glm::vec3 start, end, color; };
  struct Label { glm::vec3 position, color; std::string text; };
  static constexpr unsigned MaxTextBytes = 256;
  static constexpr unsigned MaxCommands = 128, MaxLines = MaxCommands * 72;
  bool Queue(const detail::DebugPrimitive& primitive, const ScriptDebugStyle& style);
  bool QueueText(glm::vec3 position, std::string_view text, const ScriptDebugStyle& style);
  // Tested lines first, then x-ray lines. Spans remain valid until Sample/Clear.
  struct Batch { std::span<const Line> lines; unsigned depthTested = 0; std::span<const Label> labels; };
  Batch Sample(double gameTime, unsigned categories);
  void Clear() { mCommands.clear(); mLines.clear(); mLabels.clear(); }
private:
  struct Entry { detail::DebugPrimitive primitive; ScriptDebugStyle style; std::optional<double> expiry; std::string text; };
  std::vector<Entry> mCommands;
  bool Enqueue(const detail::DebugPrimitive&, const ScriptDebugStyle&, std::string_view text);
  std::vector<Line> mLines;
  std::vector<Label> mLabels;
};
}
