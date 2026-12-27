#pragma once

#include <bitset>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <glm/glm.hpp>

namespace game_ui {

inline constexpr std::size_t MaxNodes = 512;
enum class Kind { Canvas, Panel, Text, Image, Button, ProgressBar, Checkbox, Slider, TextInput, Dropdown, ScrollView };
constexpr bool IsClickable(Kind kind) { return kind == Kind::Button || kind == Kind::Checkbox; }
constexpr bool HasValueChanged(Kind kind) { return kind == Kind::Checkbox || kind == Kind::Slider || kind == Kind::TextInput || kind == Kind::Dropdown; }
constexpr bool IsPointerControl(Kind kind) { return IsClickable(kind) || kind == Kind::Slider || kind == Kind::TextInput || kind == Kind::Dropdown; }
constexpr bool HasText(Kind kind) { return kind == Kind::Text || IsClickable(kind) || kind == Kind::TextInput; }
constexpr bool UsesFont(Kind kind) { return HasText(kind) || kind == Kind::Dropdown; }
inline constexpr std::size_t MaxDropdownOptions = 8;
inline constexpr std::size_t MaxDropdownLabelBytes = 80;
inline constexpr std::size_t MaxInputBytes = 256;
// Input fields store single-line UTF-8. Carets move on scalar boundaries, not grapheme clusters.
bool ValidInputText(std::string_view text);
std::string EncodeInputCharacter(char32_t code);
enum class TextEdit { Insert, Backspace, Delete, Left, Right, Home, End, SelectAll, Paste };
struct TextSelection {
  std::optional<std::size_t> caret, anchor; // UTF-8 byte offsets, unset caret means end.
};
// Returns true only if text changed. An invalid or oversized paste is atomic.
bool EditInputText(std::string& text, TextSelection& selection, TextEdit edit,
                   char32_t character = 0, bool extend = false, std::string_view paste = {});
std::string_view SelectedInputText(std::string_view text, const TextSelection& selection);
struct Transform {
  glm::vec2 anchorMin{0}, anchorMax{0}, pivot{0};
  glm::vec2 position{0}, size{100, 40}, scale{1};
};
struct ProgressBinding {
  std::string object, value, maximum; // Authored GameObject GUID and variable keys.
};
struct Node {
  std::string id, parent, name;
  Kind kind = Kind::Panel;
  Transform transform;
  glm::vec2 referenceSize{1920, 1080}; // Canvas only.
  bool visible = true, enabled = true;
  bool modal = false; // Panel only. Topmost visible/enabled modal restricts pointer input to its subtree.
  bool checked = false; // Checkbox only.
  int zOrder = 0;
  glm::vec4 color{1}, hoverColor{0.85f, 0.85f, 0.85f, 1}, pressColor{0.65f, 0.65f, 0.65f, 1};
  glm::vec4 fillColor{0.3f, 0.8f, 0.35f, 1};
  std::string text, image, font; // Asset-relative references for image and font.
  float fontSize = 24, value = 0, maximum = 100;
  float minimum = 0; // Slider only.
  std::optional<ProgressBinding> progressBinding;
  std::vector<std::string> options; // Dropdown only.
  int selectedOption = 0;
  float contentHeight = 0; // ScrollView only, in local layout units.
  float contentWidth = 0; // ScrollView only; zero preserves vertical-only layout.
  float scrollY = 0, scrollX = 0; // Play-only offsets; never serialized.
  TextSelection textSelection; // Play-only; never serialized.
};
using Document = std::vector<Node>;
struct Rect {
  glm::vec2 origin{0}, size{0};
  bool contains(glm::vec2 point) const;
  bool Empty() const { return size.x <= 0 || size.y <= 0; }
  Rect Intersect(Rect other) const;
};
struct Element {
  std::size_t index;
  Rect bounds;
  bool enabled;
  glm::vec2 pixelScale{1};
  std::size_t subtreeEnd; // Exclusive index into the paint-order layout.
  Rect clip; // Viewport intersected with all enclosing scroll view bounds.
  Rect VisibleBounds() const { return bounds.Intersect(clip); }
};

struct CheckboxGeometry {
  Rect box, mark;
  float labelX;
};
// Shared geometry for the editor preview and the Play renderer, in pixels.
CheckboxGeometry LayoutCheckbox(const Element& element);

struct SliderGeometry { Rect track, fill, thumb; };
SliderGeometry LayoutSlider(const Node& node, const Element& element);

// A valid forest has only canvases at its roots. Links are GUIDs within this document.
bool ValidateNode(const Node& node);
bool Validate(const Document& nodes);
bool Interactive(const Document& nodes, const Node& node);
// Pixel coordinates, origin top-left. Stable hierarchical paint order, parents before children.
std::vector<Element> Layout(const Document& nodes, Rect viewport);
std::optional<std::size_t> TopModal(const Document&, const std::vector<Element>&);
// Returns true if a scroller owns the wheel even when it cannot move at its boundary.
// A nested view at its limit lets the nearest eligible ancestor try the same wheel step.
enum class ScrollAxis { X, Y };
bool ScrollAt(Document&, const std::vector<Element>&, glm::vec2 point, double verticalSteps, double horizontalSteps = 0);
struct ScrollMetrics { float offset, limit; }; // Local layout units.
std::optional<ScrollMetrics> MeasureScrollView(const Document&, Rect viewport, const Node&);
std::optional<Rect> ScrollThumb(const Node&, const Element&, ScrollAxis axis = ScrollAxis::Y);

struct DropdownState {
  std::string id;
  int highlighted = 0;
  std::optional<int> pressed;
  void Reset() { *this = {}; }
};
struct DropdownPopup {
  Rect bounds;
  float rowHeight;
  int count;
  Rect Row(int index) const;
  std::optional<int> Hit(glm::vec2 point) const;
};
// Popup rows are wholly inside the viewport and respect the current modal's scope.
std::optional<DropdownPopup> LayoutDropdown(const Document&, const std::vector<Element>&, Rect viewport, std::string_view id);

// Keyboard focus reuses pointer control types and the topmost modal's layout scope.
class Focus {
public:
  const std::string& Target() const { return mTarget; }
  void Reset() { mTarget.clear(); }
  void Revalidate(const Document&, const std::vector<Element>&, Rect viewport);
  bool Select(const Document&, const std::vector<Element>&, Rect viewport, std::string_view id);
  bool Traverse(const Document&, const std::vector<Element>&, Rect viewport, bool backwards);
private:
  std::string mTarget;
};

// Hardware-independent ownership for the five buttons reserved by a modal menu.
enum class PadButton : std::size_t { Up, Down, Left, Right, Confirm, Count };
using PadButtons = std::bitset<static_cast<std::size_t>(PadButton::Count)>;
class PadCapture {
public:
  // Samples already held on connection establish a baseline, never a UI activation.
  PadButtons Sample(bool connected, PadButtons down, bool modal);
  PadButtons Owned() const { return mOwned; }
  void Reset() { *this = {}; }
private:
  PadButtons mPrevious, mOwned;
  bool mConnected = false;
};

struct PointerResult {
  bool consumed = false;
  std::string clicked;
  struct SliderSample { std::string id; float fraction; };
  std::optional<SliderSample> slider;
  struct ScrollSample { std::size_t index; float offset; ScrollAxis axis; }; // Applies to the document used for this update.
  std::optional<ScrollSample> scroll;
};
class Pointer {
public:
  // Feed GLFW-style position and left button edges, not frame-polled button state.
  PointerResult Update(const Document&, const std::vector<Element>&, Rect viewport,
                       glm::vec2 point, bool pressed, bool released);
  void Reset() { *this = {}; }
  void ClearHover() { mHovered.clear(); }
  bool Captured() const { return mCaptured; }
  std::string_view DraggedScroll() const { return mScrollTarget; }
  ScrollAxis DraggedAxis() const { return mScrollAxis; }
  const std::string& Hovered() const { return mHovered; }
  const std::string& Pressed() const { return mPressed; }
private:
  std::string mHovered, mPressed, mScrollTarget;
  bool mScrollGesture = false;
  float mScrollGrab = 0;
  ScrollAxis mScrollAxis = ScrollAxis::Y;
  bool mCaptured = false, mSliderGesture = false;
};

} // namespace game_ui
