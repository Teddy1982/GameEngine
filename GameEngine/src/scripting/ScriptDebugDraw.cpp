#include "ScriptDebugDraw.h"

#include <algorithm>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

namespace scripting {
namespace {
using Shape = detail::DebugShape;
constexpr unsigned Segments = 16;
constexpr float MaxExtent = 1e6f;
bool Bounded(glm::vec3 v) {
  return IsFinite(v) && glm::all(glm::lessThanEqual(glm::abs(v), glm::vec3(MaxExtent)));
}
bool Positive(float v) { return std::isfinite(v) && v > 0 && v <= MaxExtent; }
bool Valid(const detail::DebugPrimitive& p) {
  if (!Bounded(p.origin)) return false;
  switch (p.shape) {
    case Shape::Line: case Shape::Arrow: return Bounded(p.vector) && glm::length(p.vector - p.origin) > 1e-6f;
    case Shape::Point: return true;
    case Shape::Box: return Bounded(p.vector) && Bounded(p.rotation) && glm::all(glm::greaterThan(p.vector, glm::vec3(0)));
    case Shape::Sphere: return Positive(p.radius);
    case Shape::Capsule: return Positive(p.radius) && Positive(p.height) && p.height >= 2 * p.radius;
  }
  return false;
}

void Tessellate(const detail::DebugPrimitive& p, glm::vec3 color, std::vector<ScriptDebugDraw::Line>& lines) {
  const auto line = [&](glm::vec3 a, glm::vec3 b) { lines.push_back({a, b, color}); };
  const auto arc = [&](glm::vec3 center, glm::vec3 x, glm::vec3 y, float sweep, unsigned sides) {
    auto previous = center + x;
    for (unsigned i = 1; i <= sides; ++i) {
      const float angle = sweep * (float(i) / float(sides));
      const auto next = center + std::cos(angle) * x + std::sin(angle) * y;
      line(previous, next);
      previous = next;
    }
  };
  if (p.shape == Shape::Line || p.shape == Shape::Arrow) line(p.origin, p.vector);
  if (p.shape == Shape::Arrow) {
    const auto delta = p.vector - p.origin;
    const auto forward = glm::normalize(delta);
    const auto side = glm::normalize(glm::cross(forward, std::abs(forward.y) < 0.9f ? glm::vec3(0,1,0) : glm::vec3(1,0,0)));
    const auto size = glm::length(delta) * 0.2f;
    const auto base = p.vector - forward * size;
    line(p.vector, base + side * size * 0.45f);
    line(p.vector, base - side * size * 0.45f);
  } else if (p.shape == Shape::Point) {
    for (unsigned i = 0; i < 3; ++i) {
      glm::vec3 axis(0); axis[i] = 0.1f;
      line(p.origin - axis, p.origin + axis);
    }
  } else if (p.shape == Shape::Box) {
    const auto q = glm::quat(glm::radians(p.rotation));
    glm::vec3 corners[8];
    for (unsigned i = 0; i < 8; ++i) {
      const glm::vec3 sign(i & 1 ? 1 : -1, i & 2 ? 1 : -1, i & 4 ? 1 : -1);
      corners[i] = p.origin + q * (sign * p.vector * 0.5f);
    }
    for (unsigned i = 0; i < 8; ++i) for (unsigned bit : {1u,2u,4u})
      if (!(i & bit)) line(corners[i], corners[i | bit]);
  } else if (p.shape == Shape::Sphere || p.shape == Shape::Capsule) {
    const glm::vec3 x(p.radius,0,0), y(0,p.radius,0), z(0,0,p.radius);
    const float h = p.shape == Shape::Capsule ? p.height * 0.5f - p.radius : 0;
    if (h == 0) {
      arc(p.origin, x, y, glm::two_pi<float>(), Segments);
      arc(p.origin, x, z, glm::two_pi<float>(), Segments);
      arc(p.origin, z, y, glm::two_pi<float>(), Segments);
    } else {
      const auto top = p.origin + glm::vec3(0,h,0), bottom = p.origin - glm::vec3(0,h,0);
      for (const auto& center : {top, bottom}) arc(center, x, z, glm::two_pi<float>(), Segments);
      for (const auto& axis : {x, z}) {
        arc(top, axis, y, glm::pi<float>(), Segments / 2);
        arc(bottom, axis, -y, glm::pi<float>(), Segments / 2);
        line(bottom + axis, top + axis); line(bottom - axis, top - axis);
      }
    }
  }
}
}

bool ScriptDebugDraw::Queue(const detail::DebugPrimitive& p, const ScriptDebugStyle& s) {
  return Valid(p) && Enqueue(p, s, {});
}

bool ScriptDebugDraw::QueueText(glm::vec3 position, std::string_view text, const ScriptDebugStyle& style) {
  if (!Bounded(position) || text.empty() || text.size() > MaxTextBytes || text.find('\0') != text.npos ||
      !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), nullptr, 0)) return false;
  auto overlay = style;
  overlay.depthTest = false;
  return Enqueue({Shape::Point, position}, overlay, text);
}

bool ScriptDebugDraw::Enqueue(const detail::DebugPrimitive& p, const ScriptDebugStyle& s, std::string_view text) {
  if (mCommands.size() >= MaxCommands || !IsFinite(s.color) || !std::isfinite(s.duration) ||
      s.duration < 0 || s.duration > 600 || static_cast<unsigned>(s.category) > static_cast<unsigned>(ScriptDebugCategory::AI)) return false;
  auto style = s;
  style.color = glm::clamp(style.color, glm::vec3(0), glm::vec3(1));
  mCommands.push_back({p, style, {}, std::string(text)});
  return true;
}

ScriptDebugDraw::Batch ScriptDebugDraw::Sample(double gameTime, unsigned categories) {
  std::erase_if(mCommands, [&](const Entry& entry) { return entry.expiry && gameTime >= *entry.expiry; });
  mLines.clear();
  mLabels.clear();
  unsigned depthTested = 0;
  for (const bool tested : {true, false}) {
    for (auto& entry : mCommands) {
      const auto& s = entry.style;
      if (s.depthTest != tested) continue;
      if (!entry.expiry && s.duration > 0) entry.expiry = gameTime + s.duration;
      if (!(categories & (1u << static_cast<unsigned>(s.category)))) continue;
      if (entry.text.empty()) Tessellate(entry.primitive, s.color, mLines);
      else mLabels.push_back({entry.primitive.origin, s.color, entry.text});
    }
    if (tested) depthTested = static_cast<unsigned>(mLines.size());
  }
  std::erase_if(mCommands, [](const Entry& entry) { return entry.style.duration == 0; });
  return {mLines, depthTested, mLabels};
}
}
