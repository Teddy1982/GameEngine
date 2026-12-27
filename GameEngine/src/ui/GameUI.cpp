#include "GameUI.h"
#include "../tools/SceneObjectIds.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <string_view>

namespace game_ui {
namespace {
template<class V> bool InRange(const V& v, float low, float high) {
  for (int i = 0; i < v.length(); ++i) if (!(v[i] >= low && v[i] <= high)) return false;
  return true;
}
bool TextOK(std::string_view value, std::size_t limit) {
  return value.size() <= limit && value.find('\0') == value.npos;
}
bool AssetOK(std::string_view value) {
  if (!TextOK(value, 512) || value.find_first_of("\\:") != value.npos) return false;
  if (value.empty()) return true;
  if (value.front() == '/' || value.back() == '/') return false;
  while (!value.empty()) {
    const auto slash = value.find('/');
    const auto part = value.substr(0, slash);
    if (part.empty() || part == "." || part == "..") return false;
    if (slash == value.npos) break;
    value.remove_prefix(slash + 1);
  }
  return true;
}
} // namespace

namespace {
bool SingleLineScalar(char32_t c) {
  return c >= 32 && !(c >= 127 && c <= 159) && c != 0x2028 && c != 0x2029 &&
      !(c >= 0xd800 && c <= 0xdfff) && c <= 0x10ffff;
}
}

std::string EncodeInputCharacter(char32_t c) {
  if (!SingleLineScalar(c)) return {};
  if (c < 0x80) return {static_cast<char>(c)};
  const unsigned length = c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
  std::string result(length, '\0');
  for (auto i = length - 1; i > 0; --i, c >>= 6) result[i] = static_cast<char>(0x80 | (c & 63));
  result[0] = static_cast<char>((0xff << (8 - length)) | c);
  return result;
}

bool ValidInputText(std::string_view text) {
  if (text.size() > MaxInputBytes) return false;
  while (!text.empty()) {
    const auto first = static_cast<unsigned char>(text.front());
    const unsigned count = first < 0x80 ? 1 : first >= 0xc2 && first <= 0xdf ? 2 :
        first >= 0xe0 && first <= 0xef ? 3 : first >= 0xf0 && first <= 0xf4 ? 4 : 0;
    if (!count || count > text.size()) return false;
    char32_t code = count == 1 ? first : first & (0x7f >> count);
    for (unsigned i = 1; i < count; ++i) {
      const auto next = static_cast<unsigned char>(text[i]);
      if ((next & 0xc0) != 0x80) return false;
      code = (code << 6) | (next & 63);
    }
    if (!SingleLineScalar(code) || (count == 3 && code < 0x800) || (count == 4 && code < 0x10000)) return false;
    text.remove_prefix(count);
  }
  return true;
}

namespace {
bool Continuation(std::string_view text, std::size_t index) {
  return index < text.size() && (static_cast<unsigned char>(text[index]) & 0xc0) == 0x80;
}
std::size_t InputBoundary(std::string_view text, std::size_t index) {
  index = (std::min)(index, text.size());
  while (Continuation(text, index)) --index;
  return index;
}
}

std::string_view SelectedInputText(std::string_view text, const TextSelection& selection) {
  if (!selection.anchor) return {};
  const auto pos = InputBoundary(text, selection.caret.value_or(text.size()));
  const auto anchor = InputBoundary(text, *selection.anchor);
  return text.substr((std::min)(pos, anchor), (std::max)(pos, anchor) - (std::min)(pos, anchor));
}

bool EditInputText(std::string& text, TextSelection& selection, TextEdit edit,
                   char32_t character, bool extend, std::string_view paste) {
  if (!ValidInputText(text)) return false;
  const auto pos = InputBoundary(text, selection.caret.value_or(text.size()));
  const auto anchor = InputBoundary(text, selection.anchor.value_or(pos));
  const auto lo = (std::min)(pos, anchor), hi = (std::max)(pos, anchor);
  auto previous = pos, next = pos;
  if (previous > 0) previous = InputBoundary(text, previous - 1);
  if (next < text.size()) { ++next; while (Continuation(text, next)) ++next; }
  const auto replace = [&](std::size_t start, std::size_t end, std::string_view value) {
    const bool changed = std::string_view(text).substr(start, end - start) != value;
    if (changed) text.replace(start, end - start, value);
    selection = {start + value.size(), {}};
    return changed;
  };
  auto destination = pos;
  switch (edit) {
    case TextEdit::Insert: case TextEdit::Paste: {
      const auto bytes = edit == TextEdit::Insert ? EncodeInputCharacter(character) : std::string{};
      const std::string_view value = edit == TextEdit::Insert ? std::string_view(bytes) : paste;
      if (value.empty() || !ValidInputText(value) || text.size() - (hi - lo) + value.size() > MaxInputBytes) return false;
      return replace(lo, hi, value);
    }
    case TextEdit::Backspace: return lo != hi ? replace(lo, hi, {}) : replace(previous, pos, {});
    case TextEdit::Delete: return lo != hi ? replace(lo, hi, {}) : replace(pos, next, {});
    case TextEdit::Left: destination = !extend && lo != hi ? lo : previous; break;
    case TextEdit::Right: destination = !extend && lo != hi ? hi : next; break;
    case TextEdit::Home: destination = 0; break;
    case TextEdit::End: destination = text.size(); break;
    case TextEdit::SelectAll: selection = {text.size(), 0}; return false;
  }
  selection = {destination, extend ? std::optional<std::size_t>(anchor) : std::nullopt};
  return false;
}

Rect Rect::Intersect(Rect other) const {
  const auto lo = glm::max(origin, other.origin);
  return {lo, glm::max(glm::vec2(0), glm::min(origin + size, other.origin + other.size) - lo)};
}

bool Rect::contains(glm::vec2 p) const {
  return p.x >= origin.x && p.y >= origin.y && p.x < origin.x + size.x && p.y < origin.y + size.y;
}

CheckboxGeometry LayoutCheckbox(const Element& e) {
  const float side = std::min({20.f * e.pixelScale.y, e.bounds.size.y, e.bounds.size.x});
  const Rect box{e.bounds.origin + glm::vec2(0, (e.bounds.size.y - side) * 0.5f), glm::vec2(side)};
  return {box, {box.origin + glm::vec2(side * 0.2f), glm::vec2(side * 0.6f)},
      box.origin.x + side + 6.f * e.pixelScale.x};
}

namespace {
float ThumbWidth(const Element& e) { return std::min(e.bounds.size.x * 0.5f, 12.f * e.pixelScale.x); }
}

SliderGeometry LayoutSlider(const Node& n, const Element& e) {
  const float width = ThumbWidth(e);
  const float fraction = static_cast<float>((double(n.value) - n.minimum) / (double(n.maximum) - n.minimum));
  const float travel = e.bounds.size.x - width;
  const float trackHeight = std::min(e.bounds.size.y, 6.f * e.pixelScale.y);
  const Rect track{e.bounds.origin + glm::vec2(width * 0.5f, (e.bounds.size.y - trackHeight) * 0.5f),
      {travel, trackHeight}};
  return {track, {track.origin, {track.size.x * fraction, track.size.y}},
      {e.bounds.origin + glm::vec2(travel * fraction, 0), {width, e.bounds.size.y}}};
}

bool ValidateNode(const Node& n) {
  const auto& t = n.transform;
  if (n.id.empty() || scene_object_ids::Canonical(n.id) != n.id ||
      n.name.empty() || !TextOK(n.name, 128) || !TextOK(n.text, 4096) || !AssetOK(n.image) || !AssetOK(n.font) ||
      static_cast<unsigned>(n.kind) > static_cast<unsigned>(Kind::ScrollView) ||
      (n.kind == Kind::TextInput && !ValidInputText(n.text)) || (n.checked && n.kind != Kind::Checkbox) ||
      (n.kind == Kind::Canvas) != n.parent.empty() || (n.modal && n.kind != Kind::Panel) ||
      !InRange(t.anchorMin, 0, 1) || !InRange(t.anchorMax, 0, 1) || glm::any(glm::greaterThan(t.anchorMin, t.anchorMax)) ||
      !InRange(t.pivot, 0, 1) || !InRange(t.position, -32768, 32768) || !InRange(t.size, 0, 32768) ||
      !InRange(t.scale, 0.01f, 8) || !InRange(n.referenceSize, 1, 16384) ||
      !InRange(n.color, 0, 1) || !InRange(n.hoverColor, 0, 1) || !InRange(n.pressColor, 0, 1) ||
      !InRange(n.fillColor, 0, 1) || !(n.fontSize >= 1 && n.fontSize <= 512) ||
      !std::isfinite(n.minimum) || !std::isfinite(n.maximum) || !(n.maximum > n.minimum) ||
      !(n.value >= n.minimum && n.value <= n.maximum) || (n.kind != Kind::Slider && n.minimum != 0)) return false;
  if (n.kind == Kind::Dropdown) {
    if (n.options.empty() || n.options.size() > MaxDropdownOptions || n.selectedOption < 0 ||
        static_cast<std::size_t>(n.selectedOption) >= n.options.size()) return false;
    for (const auto& option : n.options)
      if (option.empty() || option.size() > MaxDropdownLabelBytes || !ValidInputText(option)) return false;
  } else if (!n.options.empty() || n.selectedOption != 0) return false;
  if (n.kind == Kind::ScrollView) {
    if (!(n.contentHeight >= 1 && n.contentHeight <= 32768) || !(n.contentWidth == 0 || (n.contentWidth >= 1 && n.contentWidth <= 32768)) ||
        !(n.scrollY >= 0 && n.scrollY <= n.contentHeight) || !(n.scrollX >= 0 && n.scrollX <= n.contentWidth)) return false;
  } else if (n.contentHeight != 0 || n.contentWidth != 0 || n.scrollY != 0 || n.scrollX != 0) return false;
  if (n.progressBinding) {
    const auto& b = *n.progressBinding;
    if (n.kind != Kind::ProgressBar || b.object.empty() || scene_object_ids::Canonical(b.object) != b.object ||
        b.value.empty() || !TextOK(b.value, 128) || !TextOK(b.maximum, 128)) return false;
  }
  return true;
}

bool Interactive(const Document& nodes, const Node& node) {
  const Node* n = &node;
  for (unsigned depth = 0; depth <= 16; ++depth) {
    if (!n->visible || !n->enabled) return false;
    if (n->parent.empty()) return true;
    const auto it = std::find_if(nodes.begin(), nodes.end(), [&](const auto& p) { return p.id == n->parent; });
    if (it == nodes.end()) return false;
    n = &*it;
  }
  return false;
}

bool Validate(const Document& nodes) {
  if (nodes.size() > MaxNodes) return false;
  std::map<std::string_view, std::size_t> ids;
  for (std::size_t i = 0; i < nodes.size(); ++i)
    if (!ValidateNode(nodes[i]) || !ids.emplace(nodes[i].id, i).second) return false;
  for (const auto& n : nodes) {
    const Node* current = &n;
    unsigned depth = 0;
    while (!current->parent.empty()) {
      const auto parent = ids.find(current->parent);
      if (parent == ids.end() || ++depth > 16) return false; // Also bounds cycles.
      current = &nodes[parent->second];
    }
  }
  return true;
}

namespace {
int Coordinate(ScrollAxis axis) { return axis == ScrollAxis::X ? 0 : 1; }
struct ScrollGeometry { glm::vec2 page, limit; };
ScrollGeometry MeasureScroll(const Node& n, const Element& e) {
  const auto content = glm::vec2(n.contentWidth, n.contentHeight);
  const auto gutter = glm::min(e.bounds.size * 0.25f, glm::max(glm::vec2(8), e.pixelScale * 12.f));
  auto page = e.bounds.size;
  // Each bar may cause overflow on the other axis. The flags only ever turn on.
  for (int pass = 0; pass < 2; ++pass) {
    const auto visible = page / e.pixelScale;
    page = e.bounds.size - glm::vec2(content.y > visible.y ? gutter.x : 0.f,
                                     content.x > visible.x ? gutter.y : 0.f);
  }
  return {page, glm::max(glm::vec2(0), content - page / e.pixelScale)};
}
float EffectiveOffset(const Node& n, const ScrollGeometry& g, ScrollAxis axis) {
  return std::clamp(axis == ScrollAxis::X ? n.scrollX : n.scrollY, 0.f, g.limit[Coordinate(axis)]);
}
}

std::vector<Element> Layout(const Document& nodes, Rect viewport) {
  if (!InRange(viewport.origin, -1e6f, 1e6f) || !InRange(viewport.size, 1, 1e6f) || !Validate(nodes)) return {};
  std::map<std::string_view, std::vector<std::size_t>> children;
  for (std::size_t i = 0; i < nodes.size(); ++i) children[nodes[i].parent].push_back(i);
  for (auto& pair : children) std::stable_sort(pair.second.begin(), pair.second.end(), [&](auto a, auto b) {
    return nodes[a].zOrder < nodes[b].zOrder;
  });
  std::vector<Element> result;
  result.reserve(nodes.size());
  const auto visit = [&](const auto& self, std::size_t i, Rect parent, glm::vec2 scale, bool enabled, Rect clip) -> void {
    const auto& n = nodes[i]; const auto& t = n.transform;
    if (!n.visible) return;
    Rect bounds;
    if (n.kind == Kind::Canvas) {
      const auto ratio = viewport.size / n.referenceSize;
      scale = glm::vec2(std::min(ratio.x, ratio.y));
      bounds.size = n.referenceSize * scale;
      bounds.origin = viewport.origin + (viewport.size - bounds.size) * 0.5f;
    } else {
      const auto stretch = (t.anchorMax - t.anchorMin) * parent.size;
      bounds.size = (stretch + t.size * scale) * t.scale;
      const auto anchor = parent.origin + t.anchorMin * parent.size + stretch * t.pivot;
      bounds.origin = anchor + t.position * scale - bounds.size * t.pivot;
      scale *= t.scale;
    }
    enabled = enabled && n.enabled;
    const auto start = result.size();
    result.push_back({i, bounds, enabled, scale, 0, clip});
    auto childParent = bounds;
    if (n.kind == Kind::ScrollView) {
      const auto g = MeasureScroll(n, result.back());
      clip = Rect{bounds.origin, g.page}.Intersect(clip);
      childParent.origin -= glm::vec2(EffectiveOffset(n, g, ScrollAxis::X), EffectiveOffset(n, g, ScrollAxis::Y)) * scale;
      childParent.size = glm::max(g.page, glm::vec2(n.contentWidth, n.contentHeight) * scale);
    }
    if (!clip.Empty()) if (const auto it = children.find(n.id); it != children.end())
      for (const auto child : it->second) self(self, child, childParent, scale, enabled, clip);
    result[start].subtreeEnd = result.size();
  };
  for (auto root : children[std::string_view{}]) visit(visit, root, viewport, glm::vec2(1), true, viewport);
  return result;
}

std::optional<std::size_t> TopModal(const Document& nodes, const std::vector<Element>& layout) {
  for (std::size_t i = layout.size(); i > 0; --i) {
    const auto& e = layout[i - 1];
    if (e.enabled && e.index < nodes.size() && nodes[e.index].modal && !e.VisibleBounds().Empty()) return i - 1;
  }
  return {};
}

std::optional<ScrollMetrics> MeasureScrollView(const Document& nodes, Rect viewport, const Node& node) {
  if (node.kind != Kind::ScrollView) return {};
  const auto layout = Layout(nodes, viewport);
  const auto found = std::find_if(layout.begin(), layout.end(), [&](const auto& e) { return &nodes[e.index] == &node; });
  if (found == layout.end() || found->VisibleBounds().Empty()) return {};
  const auto g = MeasureScroll(node, *found);
  return ScrollMetrics{EffectiveOffset(node, g, ScrollAxis::Y), g.limit.y};
}

std::optional<Rect> ScrollThumb(const Node& n, const Element& e, ScrollAxis axis) {
  if (n.kind != Kind::ScrollView || e.bounds.Empty()) return {};
  const auto g = MeasureScroll(n, e);
  const int a = Coordinate(axis), b = 1 - a;
  const float limit = g.limit[a], length = g.page[a];
  if (limit <= 0 || length <= 0) return {};
  const float visible = length / e.pixelScale[a];
  const float thumb = std::clamp(length * (visible / (visible + limit)), (std::min)(length * 0.8f, 8.f), length);
  Rect r{e.bounds.origin, {}};
  r.origin[a] += (length - thumb) * EffectiveOffset(n, g, axis) / limit;
  r.origin[b] += g.page[b];
  r.size[a] = thumb;
  r.size[b] = e.bounds.size[b] - g.page[b];
  return r;
}

namespace {
bool ScrollAxisAt(Document& nodes, const std::vector<Element>& layout, glm::vec2 point, double steps, ScrollAxis axis) {
  if (!std::isfinite(steps) || steps == 0) return false;
  const auto modal = TopModal(nodes, layout);
  const auto first = modal ? *modal + 1 : 0;
  const auto last = modal ? layout[*modal].subtreeEnd : layout.size();
  std::optional<std::size_t> owner;
  bool consumed = false;
  for (auto i = last; i > first;) {
    const auto& e = layout[--i];
    auto& n = nodes[e.index];
    if (!e.enabled || !e.VisibleBounds().contains(point)) continue;
    if (!owner && IsPointerControl(n.kind)) owner = i; // Do not scroll through an unrelated control painted above.
    if (n.kind != Kind::ScrollView || (owner && *owner >= e.subtreeEnd)) continue;
    if (!owner) owner = i;
    if (axis == ScrollAxis::X && n.contentWidth == 0) continue;
    consumed = true;
    const auto g = MeasureScroll(n, e);
    const auto old = EffectiveOffset(n, g, axis);
    const auto next = static_cast<float>(std::clamp(double(old) + steps * 40.0, 0.0, double(g.limit[Coordinate(axis)])));
    if (next != old) { (axis == ScrollAxis::X ? n.scrollX : n.scrollY) = next; return true; }
  }
  return consumed;
}
}

bool ScrollAt(Document& nodes, const std::vector<Element>& layout, glm::vec2 point, double vertical, double horizontal) {
  // Resolve both components against the pre-event hit geometry; a diagonal event cannot retarget itself.
  const bool x = ScrollAxisAt(nodes, layout, point, horizontal, ScrollAxis::X);
  const bool y = ScrollAxisAt(nodes, layout, point, -vertical, ScrollAxis::Y);
  return x || y;
}

namespace {
// Walk the same paint-order slice as pointer hit tests, skipping off-screen controls.
template<class Visit> void VisitFocusable(const Document& nodes, const std::vector<Element>& layout, Rect viewport, Visit visit) {
  const auto modal = TopModal(nodes, layout);
  const auto last = modal ? layout[*modal].subtreeEnd : layout.size();
  for (auto i = modal ? *modal + 1 : 0; i < last; ++i) {
    const auto& e = layout[i];
    const auto r = e.VisibleBounds();
    if (!e.enabled || e.index >= nodes.size() || !IsPointerControl(nodes[e.index].kind) ||
        r.size.x <= 0 || r.size.y <= 0 || viewport.size.x <= 0 || viewport.size.y <= 0 ||
        r.origin.x >= viewport.origin.x + viewport.size.x || r.origin.x + r.size.x <= viewport.origin.x ||
        r.origin.y >= viewport.origin.y + viewport.size.y || r.origin.y + r.size.y <= viewport.origin.y) continue;
    visit(nodes[e.index].id);
  }
}
}

Rect DropdownPopup::Row(int index) const {
  return {bounds.origin + glm::vec2(0, rowHeight * index), {bounds.size.x, rowHeight}};
}
std::optional<int> DropdownPopup::Hit(glm::vec2 point) const {
  if (!bounds.contains(point)) return {};
  return (std::min)(count - 1, static_cast<int>((point.y - bounds.origin.y) / rowHeight));
}
std::optional<DropdownPopup> LayoutDropdown(const Document& nodes, const std::vector<Element>& layout,
                                           Rect viewport, std::string_view id) {
  Focus eligibility;
  if (!eligibility.Select(nodes, layout, viewport, id)) return {};
  const auto it = std::find_if(layout.begin(), layout.end(), [&](const auto& e) { return nodes[e.index].id == id; });
  if (it == layout.end()) return {};
  const auto& node = nodes[it->index];
  if (node.kind != Kind::Dropdown || node.options.empty()) return {};
  const auto r = it->VisibleBounds();
  const auto edge = viewport.origin + viewport.size;
  const float x = (std::max)(r.origin.x, viewport.origin.x);
  const float width = (std::min)(r.origin.x + r.size.x, edge.x) - x;
  const float top = std::clamp(r.origin.y, viewport.origin.y, edge.y);
  const float bottom = std::clamp(r.origin.y + r.size.y, viewport.origin.y, edge.y);
  const int count = static_cast<int>(node.options.size());
  const float above = top - viewport.origin.y, below = edge.y - bottom;
  const bool down = below >= r.size.y * count || below >= above;
  const float row = (std::min)(r.size.y, (down ? below : above) / count);
  if (width <= 0 || row < 8.f) return {};
  const float height = row * count;
  return DropdownPopup{{{x, down ? bottom : top - height}, {width, height}}, row, count};
}

bool Focus::Select(const Document& nodes, const std::vector<Element>& layout, Rect viewport, std::string_view id) {
  bool found = false;
  if (!id.empty()) VisitFocusable(nodes, layout, viewport, [&](const std::string& candidate) { found |= candidate == id; });
  if (!found) return false;
  if (mTarget != id) mTarget = id;
  return true;
}

void Focus::Revalidate(const Document& nodes, const std::vector<Element>& layout, Rect viewport) {
  if (!Select(nodes, layout, viewport, mTarget)) Reset();
}

bool Focus::Traverse(const Document& nodes, const std::vector<Element>& layout, Rect viewport, bool backwards) {
  const std::string *first = nullptr, *last = nullptr, *before = nullptr, *after = nullptr;
  bool found = false;
  VisitFocusable(nodes, layout, viewport, [&](const std::string& candidate) {
    if (!first) first = &candidate;
    if (candidate == mTarget) { before = last; found = true; }
    else if (found && !after) after = &candidate;
    last = &candidate;
  });
  const auto* target = backwards ? (before ? before : last) : (after ? after : first);
  if (!target) { Reset(); return false; }
  mTarget = *target;
  return true;
}

PadButtons PadCapture::Sample(bool connected, PadButtons down, bool modal) {
  if (!connected) { Reset(); return {}; }
  const auto pressed = down & ~mPrevious;
  mOwned &= down;
  if (modal) mOwned |= pressed;
  const auto result = mConnected && modal ? pressed : PadButtons{};
  mConnected = true;
  mPrevious = down;
  return result;
}

PointerResult Pointer::Update(const Document& nodes, const std::vector<Element>& layout, Rect viewport,
                              glm::vec2 point, bool pressed, bool released) {
  mHovered.clear();
  const auto modal = TopModal(nodes, layout);
  const auto stop = modal ? *modal + 1 : 0;
  const auto top = modal ? layout[*modal].subtreeEnd : layout.size();
  const Element* hovered = nullptr;
  const Element* heldSlider = nullptr;
  const Element* heldScroll = nullptr;
  const Element* hoveredThumb = nullptr;
  ScrollAxis hoveredAxis = ScrollAxis::Y;
  bool scrollSurface = false;
  for (auto i = top; i > stop; --i) {
    const auto& e = layout[i - 1];
    if (e.index >= nodes.size()) continue;
    const auto& n = nodes[e.index];
    if (!e.enabled) continue;
    if (n.kind == Kind::Slider && n.id == mPressed && !e.VisibleBounds().Empty()) heldSlider = &e;
    if (n.kind == Kind::ScrollView && !e.VisibleBounds().Empty()) {
      const auto g = MeasureScroll(n, e);
      for (auto axis : {ScrollAxis::X, ScrollAxis::Y}) {
        const auto thumb = ScrollThumb(n, e, axis);
        if (!thumb || thumb->size[Coordinate(axis)] >= g.page[Coordinate(axis)]) continue;
        if (n.id == mScrollTarget && axis == mScrollAxis) heldScroll = &e;
        if (!hovered && !scrollSurface && thumb->Intersect(e.clip).contains(point)) {
          hoveredThumb = &e;
          hoveredAxis = axis;
        }
      }
      if (!hovered && e.VisibleBounds().contains(point)) scrollSurface = true;
    }
    if (!hovered && !scrollSurface && IsPointerControl(n.kind) && viewport.contains(point) && e.VisibleBounds().contains(point)) {
      hovered = &e;
      mHovered = n.id;
    }
  }
  if (pressed) {
    heldSlider = hovered && nodes[hovered->index].kind == Kind::Slider ? hovered : nullptr;
    mSliderGesture = heldSlider != nullptr;
    mScrollGesture = hoveredThumb != nullptr;
    heldScroll = hoveredThumb;
    mScrollTarget.clear();
    if (heldScroll) {
      const auto& n = nodes[heldScroll->index];
      mScrollTarget = n.id;
      mScrollAxis = hoveredAxis;
      const auto a = Coordinate(mScrollAxis);
      mScrollGrab = point[a] - ScrollThumb(n, *heldScroll, mScrollAxis)->origin[a];
    }
    mCaptured = modal.has_value() || scrollSurface || !mHovered.empty();
    mPressed = mHovered;
  }
  PointerResult result{mCaptured};
  if (mSliderGesture && !heldSlider) mPressed.clear(); // Ineligible capture cannot resume mid-gesture.
  if (mCaptured && mSliderGesture && heldSlider && std::isfinite(point.x)) {
    const auto& e = *heldSlider;
    const float width = ThumbWidth(e);
    const float fraction = std::clamp((point.x - e.bounds.origin.x - width * 0.5f) / (e.bounds.size.x - width), 0.f, 1.f);
    result.slider = PointerResult::SliderSample{mPressed, fraction};
  }
  if (mScrollGesture) {
    mHovered.clear();
    if (!heldScroll) mScrollTarget.clear(); // Once invalidated, this gesture never resumes before release.
    const int a = Coordinate(mScrollAxis);
    if (mCaptured && heldScroll && !pressed && std::isfinite(point[a])) {
      const auto& n = nodes[heldScroll->index];
      const auto g = MeasureScroll(n, *heldScroll);
      const auto thumb = ScrollThumb(n, *heldScroll, mScrollAxis);
      const auto travel = g.page[a] - thumb->size[a];
      const auto desired = std::clamp((point[a] - heldScroll->bounds.origin[a] - mScrollGrab) / travel, 0.f, 1.f);
      const auto offset = desired * g.limit[a];
      if (offset != EffectiveOffset(n, g, mScrollAxis)) result.scroll = PointerResult::ScrollSample{heldScroll->index, offset, mScrollAxis};
    }
  }
  if (released) {
    if (mCaptured && !mScrollGesture && !mSliderGesture && hovered && (IsClickable(nodes[hovered->index].kind) || nodes[hovered->index].kind == Kind::Dropdown) && mPressed == mHovered)
      result.clicked = mPressed;
    mCaptured = false;
    mSliderGesture = false;
    mScrollGesture = false;
    mScrollTarget.clear();
    mPressed.clear();
  }
  return result;
}
} // namespace game_ui
