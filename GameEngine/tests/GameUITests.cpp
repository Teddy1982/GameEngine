#include "../src/ui/GameUIYaml.h"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <limits>

#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": " #x "\n"; std::exit(1); } } while (false)

int main(int argc, char** argv) {
  using namespace game_ui;
  const auto yaml = YAML::Load(R"(version: 1
nodes:
  - {id: 10000000-0000-0000-0000-000000000001, kind: canvas, name: Canvas, reference-size: [800, 600]}
  - {id: 10000000-0000-0000-0000-000000000002, parent: 10000000-0000-0000-0000-000000000001, kind: panel, name: Panel, anchor-min: [0.5, 0.5], anchor-max: [0.5, 0.5], pivot: [0.5, 0.5], size: [400, 200]}
  - {id: 10000000-0000-0000-0000-000000000003, parent: 10000000-0000-0000-0000-000000000002, kind: button, name: Button, position: [10, 10], scale: [2, 1], text: Play}
  - {id: 10000000-0000-0000-0000-000000000004, parent: 10000000-0000-0000-0000-000000000002, kind: button, name: Top, position: [10, 10], z-order: 1}
)");
  auto doc = Decode(yaml);
  CHECK(doc && doc->size() == 4);
  const auto roundtrip = Decode(YAML::Load(YAML::Dump(Encode(*doc))));
  CHECK(roundtrip && (*roundtrip)[2].transform.scale == glm::vec2(2,1) && (*roundtrip)[2].text == "Play");
  const auto oldScene = YAML::Load("version: 10.0");
  CHECK(Decode(oldScene["game-ui"]) && Decode(oldScene["game-ui"])->empty());
  CHECK(!Decode(YAML::Load("version: 2\nnodes: []")));
  const Rect viewport{{100,50},{1600,900}};
  auto layout = Layout(*doc, viewport);
  CHECK(layout.size() == 4);
  CHECK(layout[0].bounds.origin == glm::vec2(300,50));
  CHECK(layout[1].bounds.origin == glm::vec2(600,350));
  CHECK(layout[2].bounds.origin == glm::vec2(615,365) && layout[2].bounds.size == glm::vec2(300,60));
  Pointer mouse;
  CHECK(mouse.Update(*doc, layout, viewport, {620,370}, true, false).consumed);
  CHECK(mouse.Pressed() == (*doc)[3].id && mouse.Hovered() == (*doc)[3].id);
  mouse.ClearHover();
  CHECK(mouse.Hovered().empty() && mouse.Captured() && mouse.Pressed() == (*doc)[3].id);
  CHECK(mouse.Update(*doc, layout, viewport, {99,370}, false, true).clicked.empty());
  CHECK(!mouse.Update(*doc, layout, viewport, {620,370}, false, true).consumed);
  CHECK(mouse.Update(*doc, layout, viewport, {620,370}, true, true).clicked == (*doc)[3].id);
  CHECK(mouse.Update(*doc, layout, viewport, {620,370}, true, false).consumed);
  (*doc)[1].enabled = false;
  layout = Layout(*doc, viewport);
  const auto release = mouse.Update(*doc, layout, viewport, {620,370}, false, true);
  CHECK(release.consumed && release.clicked.empty() && mouse.Hovered().empty());
  // Legacy YAML is non-modal. A modal captures the full viewport and restricts hits to its subtree.
  CHECK(!(*doc)[1].modal);
  auto dialogs = *doc;
  dialogs[1].enabled = true;
  dialogs[1].modal = true;
  auto background = dialogs[2];
  background.id = "10000000-0000-0000-0000-000000000005";
  background.parent = dialogs[0].id;
  background.transform.position = {210,210};
  background.zOrder = 20;
  dialogs.push_back(background);
  const auto modalLayout = Layout(dialogs, viewport);
  CHECK(TopModal(dialogs, modalLayout) == 1);
  CHECK(mouse.Update(dialogs, modalLayout, viewport, {620,370}, true, true).clicked == dialogs[3].id);
  const auto outside = mouse.Update(dialogs, modalLayout, viewport, {101,51}, true, true);
  CHECK(outside.consumed && outside.clicked.empty() && mouse.Hovered().empty());
  CHECK(mouse.Update(dialogs, modalLayout, viewport, {620,370}, true, false).consumed);
  mouse.Reset(); // Focus loss / resize / scene change cancels click.
  CHECK(mouse.Update(dialogs, modalLayout, viewport, {620,370}, false, true).clicked.empty());
  auto saved = Decode(YAML::Load(YAML::Dump(Encode(dialogs))));
  CHECK(saved && (*saved)[1].modal && !(*saved)[0].modal);
  dialogs[1].enabled = false;
  const auto inactiveLayout = Layout(dialogs, viewport);
  CHECK(!TopModal(dialogs, inactiveLayout));
  CHECK(mouse.Update(dialogs, inactiveLayout, viewport, {620,370}, true, true).clicked == background.id);
  CHECK(mouse.Hovered() == background.id);
  mouse.Update(dialogs, inactiveLayout, viewport, {99,370}, false, false);
  CHECK(mouse.Hovered().empty());
  dialogs[2].modal = true;
  CHECK(!Validate(dialogs));
  auto controls = *doc;
  controls[1].enabled = true;
  controls[3].kind = Kind::Checkbox; controls[3].checked = true; controls[3].text = "Show HUD";
  const auto controlCopy = Decode(YAML::Load(YAML::Dump(Encode(controls))));
  CHECK(controlCopy && (*controlCopy)[3].checked && (*controlCopy)[3].text == "Show HUD");
  auto wrongChecked = Encode(controls); wrongChecked["nodes"][2]["checked"] = false;
  CHECK(!Decode(wrongChecked));
  auto invalidChecked = Encode(controls); invalidChecked["nodes"][3]["checked"] = "invalid";
  CHECK(!Decode(invalidChecked));
  auto defaults = Encode(controls); defaults["nodes"][3].remove("checked");
  CHECK(Decode(defaults) && !(*Decode(defaults))[3].checked);
  const auto controlLayout = Layout(controls, viewport);
  const auto geometry = LayoutCheckbox(controlLayout[3]);
  CHECK(geometry.box.size == glm::vec2(30) && geometry.mark.size == glm::vec2(18));
  CHECK(geometry.labelX > geometry.box.origin.x + geometry.box.size.x);
  CHECK(mouse.Update(controls, controlLayout, viewport, {680,390}, true, false).consumed); // Label also hit-tests.
  CHECK(mouse.Update(controls, controlLayout, viewport, {99,390}, false, true).clicked.empty());
  CHECK(mouse.Update(controls, controlLayout, viewport, {680,390}, true, true).clicked == controls[3].id);
  controls[3].enabled = false;
  CHECK(mouse.Update(controls, Layout(controls, viewport), viewport, {680,390}, true, true).clicked == controls[2].id);
  auto sliders = controls;
  auto& slider = sliders[3]; slider.kind = Kind::Slider; slider.enabled = true; slider.checked = false;
  slider.minimum = -10; slider.maximum = 10; slider.value = 0;
  const auto sliderCopy = Decode(YAML::Load(YAML::Dump(Encode(sliders))));
  CHECK(sliderCopy && sliderCopy->back().minimum == -10 && sliderCopy->back().value == 0);
  auto invalidRange = Encode(sliders); invalidRange["nodes"][3]["minimum"] = 10;
  CHECK(!Decode(invalidRange));
  invalidRange = Encode(sliders); invalidRange["nodes"][3]["value"] = -11;
  CHECK(!Decode(invalidRange));
  invalidRange = Encode(sliders); invalidRange["nodes"][2]["minimum"] = 0;
  CHECK(!Decode(invalidRange));
  const auto sliderLayout = Layout(sliders, viewport);
  const auto sliderGeo = LayoutSlider(slider, sliderLayout[3]);
  CHECK(sliderGeo.fill.size.x * 2 == sliderGeo.track.size.x);
  const auto center = sliderLayout[3].bounds.origin + sliderLayout[3].bounds.size * 0.5f;
  auto sample = mouse.Update(sliders, sliderLayout, viewport, center, true, false);
  CHECK(sample.consumed && sample.slider && sample.slider->id == slider.id && sample.slider->fraction == 0.5f);
  sample = mouse.Update(sliders, sliderLayout, viewport, {2000,0}, false, false);
  CHECK(sample.consumed && sample.slider && sample.slider->fraction == 1);
  sample = mouse.Update(sliders, sliderLayout, viewport, {0,0}, false, true);
  CHECK(sample.consumed && sample.clicked.empty() && sample.slider && sample.slider->fraction == 0 && !mouse.Captured());
  CHECK(mouse.Update(sliders, sliderLayout, viewport, center, true, false).slider);
  slider.enabled = false;
  sample = mouse.Update(sliders, Layout(sliders, viewport), viewport, center, false, false);
  CHECK(sample.consumed && !sample.slider);
  slider.enabled = true;
  CHECK(!mouse.Update(sliders, sliderLayout, viewport, center, false, true).slider);
  CHECK(mouse.Update(sliders, sliderLayout, viewport, center, true, false).slider);
  mouse.Reset();
  CHECK(!mouse.Update(sliders, sliderLayout, viewport, center, false, true).slider);
  auto modalSliders = sliders;
  auto popup = sliders[1];
  popup.id = "10000000-0000-0000-0000-000000000008"; popup.modal = true; popup.zOrder = 20;
  modalSliders.push_back(popup);
  CHECK(mouse.Update(sliders, sliderLayout, viewport, center, true, false).slider);
  sample = mouse.Update(modalSliders, Layout(modalSliders, viewport), viewport, center, false, false);
  CHECK(sample.consumed && !sample.slider);
  CHECK(!mouse.Update(sliders, sliderLayout, viewport, center, false, true).slider);
  sample = mouse.Update(modalSliders, Layout(modalSliders, viewport), viewport, center, true, true);
  CHECK(sample.consumed && !sample.slider && sample.clicked.empty());
  Focus focus;
  CHECK(focus.Traverse(sliders, sliderLayout, viewport, false) && focus.Target() == sliders[2].id);
  CHECK(focus.Traverse(sliders, sliderLayout, viewport, false) && focus.Target() == slider.id);
  CHECK(focus.Traverse(sliders, sliderLayout, viewport, false) && focus.Target() == sliders[2].id);
  CHECK(focus.Traverse(sliders, sliderLayout, viewport, true) && focus.Target() == slider.id);
  CHECK(!focus.Select(sliders, sliderLayout, viewport, sliders[1].id) && focus.Target() == slider.id);
  const auto modalFocusLayout = Layout(modalSliders, viewport);
  focus.Revalidate(modalSliders, modalFocusLayout, viewport);
  CHECK(focus.Target().empty() && !focus.Traverse(modalSliders, modalFocusLayout, viewport, false));
  CHECK(focus.Traverse(*saved, modalLayout, viewport, true) && focus.Target() == dialogs[3].id);
  CHECK(!focus.Select(*saved, modalLayout, viewport, background.id));
  CHECK(focus.Select(controls, controlLayout, viewport, controls[3].id)); // Mouse focus on a checkbox.
  controls[3].enabled = false;
  focus.Revalidate(controls, Layout(controls, viewport), viewport);
  CHECK(focus.Target().empty());
  sliders[2].transform.position = {2500, 0}; // Fully off-screen, though present in the layout.
  const auto clippedFocusLayout = Layout(sliders, viewport);
  CHECK(!focus.Select(sliders, clippedFocusLayout, viewport, sliders[2].id));
  CHECK(focus.Traverse(sliders, clippedFocusLayout, viewport, false) && focus.Target() == slider.id);
  focus.Reset(); CHECK(focus.Target().empty());
  PadCapture pad, otherPad;
  PadButtons confirm, up;
  confirm.set(static_cast<std::size_t>(PadButton::Confirm));
  up.set(static_cast<std::size_t>(PadButton::Up));
  CHECK(pad.Sample(true, confirm, true).none() && pad.Owned() == confirm); // Connected while held.
  CHECK(pad.Sample(true, confirm, true).none());
  CHECK(pad.Sample(true, confirm, false).none() && pad.Owned() == confirm); // Menu closed while held.
  CHECK(pad.Sample(true, {}, false).none() && pad.Owned().none());
  CHECK(pad.Sample(true, confirm, false).none() && pad.Owned().none()); // Gameplay owns this press.
  CHECK(pad.Sample(true, confirm | up, true) == up && pad.Owned() == up); // Menu opened while A held.
  CHECK(otherPad.Sample(true, {}, true).none() && otherPad.Owned().none());
  CHECK(pad.Sample(true, {}, true).none() && pad.Owned().none());
  CHECK(pad.Sample(true, confirm, true) == confirm && pad.Owned() == confirm);
  CHECK(pad.Sample(false, confirm, true).none() && pad.Owned().none());
  CHECK(pad.Sample(true, confirm, true).none() && pad.Owned() == confirm); // Reconnect.
  pad.Reset();
  CHECK(pad.Sample(true, confirm, true).none() && pad.Owned() == confirm); // Focus regained.
  (*doc)[1].visible = false;
  CHECK(Layout(*doc, viewport).size() == 1);
  auto invalid = *doc;
  invalid[1].parent = invalid[2].id;
  CHECK(!Validate(invalid));
  invalid = *doc; invalid[2].id = invalid[3].id;
  CHECK(!Validate(invalid));
  invalid = *doc; invalid[2].image = "Textures/../bad.png";
  CHECK(!Validate(invalid));
  invalid = *doc; invalid[2].transform.position.x = std::numeric_limits<float>::quiet_NaN();
  CHECK(!Validate(invalid));
  const auto umlaut = EncodeInputCharacter(U'\u00fc');
  const auto emoji = EncodeInputCharacter(U'\U0001f600');
  CHECK(umlaut == "\xc3\xbc" && emoji == "\xf0\x9f\x98\x80");
  CHECK(EncodeInputCharacter(0xd800).empty() && EncodeInputCharacter(0x110000).empty());
  CHECK(!ValidInputText("\xc0\xaf") && !ValidInputText("\xe0\x80\xaf") && !ValidInputText("\xf4\x90\x80\x80"));
  CHECK(!ValidInputText("\xc3") && !ValidInputText("a\nb") && !ValidInputText("\xe2\x80\xa8") && !ValidInputText("\x7f"));
  std::string typed = "A" + umlaut + emoji;
  TextSelection selection;
  CHECK(!EditInputText(typed, selection, TextEdit::Left) && selection.caret == 3);
  CHECK(!EditInputText(typed, selection, TextEdit::Left) && selection.caret == 1);
  CHECK(!EditInputText(typed, selection, TextEdit::Right) && selection.caret == 3);
  CHECK(EditInputText(typed, selection, TextEdit::Insert, U'X') && typed == "A" + umlaut + "X" + emoji && selection.caret == 4);
  CHECK(EditInputText(typed, selection, TextEdit::Delete) && typed == "A" + umlaut + "X" && selection.caret == 4);
  CHECK(!EditInputText(typed, selection, TextEdit::Delete));
  CHECK(EditInputText(typed, selection, TextEdit::Backspace) && selection.caret == 3);
  CHECK(EditInputText(typed, selection, TextEdit::Backspace) && typed == "A" && selection.caret == 1);
  CHECK(!EditInputText(typed, selection, TextEdit::Home) && selection.caret == 0);
  CHECK(!EditInputText(typed, selection, TextEdit::Backspace) && typed == "A");
  CHECK(!EditInputText(typed, selection, TextEdit::End) && selection.caret == 1);
  std::string full(MaxInputBytes, 'x');
  CHECK(!EditInputText(full, selection, TextEdit::Insert, U'X') && full.size() == MaxInputBytes && selection.caret == 1);
  std::string mixed = typed + umlaut + emoji;
  selection = {};
  CHECK(!EditInputText(mixed, selection, TextEdit::Left, 0, true) && SelectedInputText(mixed, selection) == emoji);
  CHECK(!EditInputText(mixed, selection, TextEdit::Left, 0, true) && SelectedInputText(mixed, selection) == umlaut + emoji);
  CHECK(!EditInputText(mixed, selection, TextEdit::Paste, 0, false, "line\nbreak") && selection.caret == 1 && selection.anchor == 7);
  CHECK(!EditInputText(mixed, selection, TextEdit::Paste, 0, false, "\xc3") && SelectedInputText(mixed, selection) == umlaut + emoji);
  CHECK(!EditInputText(mixed, selection, TextEdit::Right) && selection.caret == 7 && !selection.anchor);
  CHECK(!EditInputText(mixed, selection, TextEdit::Home, 0, true) && SelectedInputText(mixed, selection) == mixed);
  CHECK(!EditInputText(mixed, selection, TextEdit::Paste, 0, false, mixed) && !selection.anchor);
  CHECK(!EditInputText(full, selection, TextEdit::SelectAll) && SelectedInputText(full, selection).size() == MaxInputBytes);
  CHECK(EditInputText(full, selection, TextEdit::Paste, 0, false, emoji) && full == emoji && selection.caret == 4);
  CHECK(!EditInputText(full, selection, TextEdit::SelectAll));
  CHECK(EditInputText(full, selection, TextEdit::Insert, U'Z') && full == "Z" && !selection.anchor);
  CHECK(!EditInputText(full, selection, TextEdit::SelectAll));
  CHECK(EditInputText(full, selection, TextEdit::Delete) && full.empty());
  (*doc)[1].visible = true; (*doc)[1].enabled = true;
  (*doc)[3].kind = Kind::TextInput; (*doc)[3].text = typed; (*doc)[3].textSelection = {1, 0};
  const auto inputLayout = Layout(*doc, viewport);
  CHECK(inputLayout.size() == 4);
  Focus inputFocus;
  CHECK(inputFocus.Select(*doc, inputLayout, viewport, (*doc)[3].id));
  Pointer inputPointer;
  const auto inputCenter = inputLayout.back().bounds.origin + inputLayout.back().bounds.size * 0.5f;
  CHECK(inputPointer.Update(*doc, inputLayout, viewport, inputCenter, true, false).consumed);
  CHECK(inputPointer.Update(*doc, inputLayout, viewport, inputCenter, false, true).clicked.empty());
  const auto inputCopy = Decode(YAML::Load(YAML::Dump(Encode(*doc))));
  CHECK(inputCopy && inputCopy->back().kind == Kind::TextInput && inputCopy->back().text == typed && !inputCopy->back().textSelection.caret && !inputCopy->back().textSelection.anchor);
  (*doc)[3].text.assign(MaxInputBytes + 1, 'x'); CHECK(!Validate(*doc));
  auto dropdownDoc = Decode(yaml).value();
  auto& dropdown = dropdownDoc.back();
  dropdown.kind = Kind::Dropdown; dropdown.options = {"Normal", "Compact"}; dropdown.selectedOption = 1;
  const auto copyDropdown = Decode(YAML::Load(YAML::Dump(Encode(dropdownDoc))));
  CHECK(copyDropdown && copyDropdown->back().options == dropdown.options && copyDropdown->back().selectedOption == 1);
  dropdown.selectedOption = -1; CHECK(!Validate(dropdownDoc)); dropdown.selectedOption = 0;
  dropdown.options[0] = "bad\nlabel"; CHECK(!Validate(dropdownDoc)); dropdown.options[0] = "Normal";
  auto invalidDropdown = Encode(dropdownDoc);
  invalidDropdown["nodes"][3]["options"] = std::string("not a list"); CHECK(!Decode(invalidDropdown));
  invalidDropdown = Encode(dropdownDoc);
  invalidDropdown["nodes"][2]["selected-option"] = 0; CHECK(!Decode(invalidDropdown));
  dropdown.transform.position.y = 330;
  auto dropdownLayout = Layout(dropdownDoc, viewport);
  const auto choicePopup = LayoutDropdown(dropdownDoc, dropdownLayout, viewport, dropdown.id);
  CHECK(choicePopup && choicePopup->count == 2 && choicePopup->bounds.origin.y < dropdownLayout.back().bounds.origin.y);
  CHECK(choicePopup->Hit(choicePopup->Row(1).origin + glm::vec2(1,1)) == 1 && !choicePopup->Hit(choicePopup->bounds.origin - glm::vec2(1)));
  CHECK(!LayoutDropdown(dropdownDoc, dropdownLayout, viewport, dropdownDoc[2].id));
  const auto buttonPoint = dropdownLayout.back().bounds.origin + glm::vec2(1,1);
  Pointer dropdownPointer;
  CHECK(dropdownPointer.Update(dropdownDoc, dropdownLayout, viewport, buttonPoint, true, false).consumed);
  CHECK(dropdownPointer.Update(dropdownDoc, dropdownLayout, viewport, buttonPoint, false, true).clicked == dropdown.id);
  Node blockingModal;
  blockingModal.id = "10000000-0000-0000-0000-000000000099";
  blockingModal.parent = dropdownDoc.front().id; blockingModal.name = "Blocking"; blockingModal.modal = true;
  blockingModal.zOrder = 20;
  const auto dropdownId = dropdown.id;
  dropdownDoc.push_back(std::move(blockingModal));
  CHECK(!LayoutDropdown(dropdownDoc, Layout(dropdownDoc, viewport), viewport, dropdownId));
  dropdownDoc.pop_back();
  dropdownDoc[1].enabled = false;
  CHECK(!LayoutDropdown(dropdownDoc, Layout(dropdownDoc, viewport), viewport, dropdownId));
  auto scrollDoc = Decode(yaml).value();
  auto& view = scrollDoc[1]; view.kind = Kind::ScrollView; view.contentHeight = 330;
  view.transform = {}; view.transform.size = {180, 90};
  scrollDoc[2].transform = {}; scrollDoc[2].transform.position = {0, 100};
  scrollDoc[3].kind = Kind::ScrollView; scrollDoc[3].contentHeight = 90;
  scrollDoc[3].transform = {}; scrollDoc[3].transform.position = {120, 0}; scrollDoc[3].transform.size = {50, 50};
  const auto initialScrollLayout = Layout(scrollDoc, viewport);
  const auto measured = MeasureScrollView(scrollDoc, viewport, view);
  CHECK(measured && measured->offset == 0 && measured->limit == 240);
  CHECK(!MeasureScrollView(scrollDoc, viewport, scrollDoc[2]));
  CHECK(!MeasureScrollView(scrollDoc, {}, view));
  const auto origin = initialScrollLayout[1].bounds.origin;
  const auto innerPoint = origin + glm::vec2(125, 10) * initialScrollLayout[1].pixelScale;
  const auto outerPoint = origin + glm::vec2(10, 10) * initialScrollLayout[1].pixelScale;
  const auto hiddenPoint = initialScrollLayout[2].bounds.origin + glm::vec2(5);
  CHECK(initialScrollLayout[2].VisibleBounds().Empty() && ScrollThumb(view, initialScrollLayout[1]));
  Focus scrollFocus;
  CHECK(!scrollFocus.Select(scrollDoc, initialScrollLayout, viewport, scrollDoc[2].id));
  Pointer scrollPointer;
  CHECK(!scrollPointer.Update(scrollDoc, initialScrollLayout, viewport, hiddenPoint, true, true).consumed);
  CHECK(scrollPointer.Update(scrollDoc, initialScrollLayout, viewport, outerPoint, true, true).consumed);
  CHECK(ScrollAt(scrollDoc, initialScrollLayout, innerPoint, -1) && scrollDoc[3].scrollY == 40 && view.scrollY == 0);
  CHECK(ScrollAt(scrollDoc, Layout(scrollDoc, viewport), innerPoint, -1) && view.scrollY == 40);
  const auto scrolledLayout = Layout(scrollDoc, viewport);
  CHECK(MeasureScrollView(scrollDoc, viewport, view)->offset == 40);
  view.transform.size.y = 310;
  CHECK(MeasureScrollView(scrollDoc, viewport, view)->offset == 20);
  view.transform.size.y = 90;
  CHECK(scrollFocus.Select(scrollDoc, scrolledLayout, viewport, scrollDoc[2].id));
  CHECK(scrolledLayout[2].VisibleBounds().size.y < scrolledLayout[2].bounds.size.y);
  const auto activePoint = scrolledLayout[2].VisibleBounds().origin + glm::vec2(1);
  CHECK(scrollPointer.Update(scrollDoc, scrolledLayout, viewport, activePoint, true, true).clicked == scrollDoc[2].id);
  CHECK(ScrollAt(scrollDoc, scrolledLayout, outerPoint, -1e20) && view.scrollY == 240);
  CHECK(ScrollAt(scrollDoc, Layout(scrollDoc, viewport), outerPoint, -1) && view.scrollY == 240);
  CHECK(!ScrollAt(scrollDoc, scrolledLayout, outerPoint, std::numeric_limits<double>::quiet_NaN()));
  auto modalScroll = scrollDoc;
  Node scrollModal;
  scrollModal.id = "10000000-0000-0000-0000-000000000098";
  scrollModal.parent = modalScroll.front().id; scrollModal.name = "Modal";
  scrollModal.modal = true; scrollModal.zOrder = 20;
  modalScroll.push_back(scrollModal);
  CHECK(!ScrollAt(modalScroll, Layout(modalScroll, viewport), outerPoint, 1) && modalScroll[1].scrollY == 240);
  auto nestedClip = scrollDoc;
  nestedClip[1].scrollY = 0;
  Node nestedButton;
  nestedButton.id = "10000000-0000-0000-0000-000000000097";
  nestedButton.name = "NestedButton"; nestedButton.kind = Kind::Button;
  nestedButton.parent = nestedClip[3].id;
  nestedButton.transform.position.y = 70;
  nestedClip.push_back(nestedButton);
  const auto nestedLayout = Layout(nestedClip, viewport);
  CHECK(nestedLayout.back().VisibleBounds().size == glm::vec2(57, 30));
  CHECK(!nestedLayout.back().VisibleBounds().contains(origin + glm::vec2(178, 45) * initialScrollLayout[1].pixelScale));
  auto cover = nestedButton;
  cover.id = "10000000-0000-0000-0000-000000000096";
  cover.parent = nestedClip.front().id; cover.zOrder = 20; cover.transform.position = {};
  nestedClip.push_back(cover);
  CHECK(!ScrollAt(nestedClip, Layout(nestedClip, viewport), outerPoint, -1) && nestedClip[1].scrollY == 0);
  auto dragDoc = scrollDoc;
  dragDoc[1].scrollY = 0;
  auto dragLayout = Layout(dragDoc, viewport);
  const auto thumb = ScrollThumb(dragDoc[1], dragLayout[1]).value();
  const auto grab = thumb.origin + thumb.size * 0.5f;
  auto move = scrollPointer.Update(dragDoc, dragLayout, viewport, grab, true, false);
  CHECK(move.consumed && !move.scroll && scrollPointer.DraggedScroll() == dragDoc[1].id);
  move = scrollPointer.Update(dragDoc, dragLayout, viewport, grab + glm::vec2(0, 1000), false, false);
  CHECK(move.consumed && move.scroll && move.scroll->index == 1 && move.scroll->offset == 240);
  dragDoc[1].scrollY = move.scroll->offset;
  dragLayout = Layout(dragDoc, viewport);
  move = scrollPointer.Update(dragDoc, dragLayout, viewport, grab, false, true);
  CHECK(move.consumed && move.clicked.empty() && move.scroll && move.scroll->offset == 0 && !scrollPointer.Captured());
  dragDoc[1].scrollY = 0; dragLayout = Layout(dragDoc, viewport);
  CHECK(scrollPointer.Update(dragDoc, dragLayout, viewport, grab, true, false).consumed);
  modalScroll[1].scrollY = 0;
  move = scrollPointer.Update(modalScroll, Layout(modalScroll, viewport), viewport, grab + glm::vec2(0, 100), false, false);
  CHECK(move.consumed && !move.scroll && scrollPointer.DraggedScroll().empty());
  move = scrollPointer.Update(dragDoc, dragLayout, viewport, grab + glm::vec2(0, 100), false, true);
  CHECK(move.consumed && !move.scroll && move.clicked.empty() && !scrollPointer.Captured());
  auto wide = scrollDoc;
  wide[1].contentWidth = 350; wide[1].scrollY = 0;
  auto both = Layout(wide, viewport);
  const auto horizontal = ScrollThumb(wide[1], both[1], ScrollAxis::X).value();
  const auto vertical = ScrollThumb(wide[1], both[1], ScrollAxis::Y).value();
  CHECK(horizontal.origin.y < both[1].bounds.origin.y + both[1].bounds.size.y);
  CHECK(horizontal.Intersect(vertical).Empty() && both[2].clip.Intersect(horizontal).Empty());
  CHECK(MeasureScrollView(wide, viewport, wide[1])->limit == 252); // Horizontal bar reduces the vertical page.
  CHECK(ScrollAt(wide, both, outerPoint, -1, 1) && wide[1].scrollX == 40 && wide[1].scrollY == 40);
  CHECK(!ScrollAt(scrollDoc, scrolledLayout, outerPoint, 0, 1)); // Existing vertical-only views.
  CHECK(wide[2].scrollX == 0 && Layout(wide, viewport)[2].bounds.origin.x < both[2].bounds.origin.x);
  both = Layout(wide, viewport);
  const auto horizontalGrab = ScrollThumb(wide[1], both[1], ScrollAxis::X).value().origin + glm::vec2(1);
  CHECK(scrollPointer.Update(wide, both, viewport, horizontalGrab, true, false).consumed);
  CHECK(scrollPointer.DraggedAxis() == ScrollAxis::X);
  const auto horizontalDrag = scrollPointer.Update(wide, both, viewport, horizontalGrab + glm::vec2(1000, -300), false, true);
  CHECK(horizontalDrag.consumed && horizontalDrag.clicked.empty() && horizontalDrag.scroll &&
      horizontalDrag.scroll->axis == ScrollAxis::X && horizontalDrag.scroll->offset == 182 && !scrollPointer.Captured());
  const auto wideCopy = Decode(YAML::Load(YAML::Dump(Encode(wide))));
  CHECK(wideCopy && (*wideCopy)[1].contentWidth == 350 && (*wideCopy)[1].scrollX == 0 && (*wideCopy)[1].scrollY == 0);
  auto badWide = Encode(wide); badWide["nodes"][1]["content-width"] = -1; CHECK(!Decode(badWide));
  badWide = Encode(wide); badWide["nodes"][2]["content-width"] = 80; CHECK(!Decode(badWide));
  auto induced = wide;
  induced[1].contentWidth = 175; induced[1].contentHeight = 91; induced[1].scrollX = induced[1].scrollY = 0;
  const auto inducedLayout = Layout(induced, viewport);
  CHECK(ScrollThumb(induced[1], inducedLayout[1], ScrollAxis::X) && MeasureScrollView(induced, viewport, induced[1])->limit == 13);
  const auto scrollRoundtrip = Decode(YAML::Load(YAML::Dump(Encode(scrollDoc))));
  CHECK(scrollRoundtrip && (*scrollRoundtrip)[1].contentHeight == 330 && (*scrollRoundtrip)[1].scrollY == 0);
  auto badScroll = Encode(scrollDoc); badScroll["nodes"][1]["content-height"] = -1; CHECK(!Decode(badScroll));
  badScroll = Encode(scrollDoc); badScroll["nodes"][2]["content-height"] = 100; CHECK(!Decode(badScroll));
  if (argc >= 2) {
    const auto scene = YAML::LoadFile(argv[1]);
    const auto sample = Decode(scene["game-ui"]);
    CHECK(sample && sample->size() == 19 && (*sample)[4].modal && (*sample)[6].modal);
    CHECK(Layout(*sample, {{0,0},{1280,720}}).size() == 16);
    CHECK((*sample)[11].kind == Kind::Checkbox && (*sample)[11].checked);
    CHECK((*sample)[1].progressBinding && (*sample)[1].progressBinding->value == "Health");
    CHECK((*sample)[13].kind == Kind::Slider && (*sample)[13].value == 1 && (*sample)[13].maximum == 1);
    const auto copy = Decode(YAML::Load(YAML::Dump(Encode(*sample))));
    CHECK(copy && (*copy)[1].progressBinding && (*copy)[1].progressBinding->maximum == "MaxHealth");
  }
  if (argc >= 3) {
    const auto scene = YAML::LoadFile(argv[2]);
    const auto standalone = Decode(scene["game-ui"]);
    CHECK(standalone);
    bool found = false;
    for (const auto& n : *standalone) if (n.name == "ShowStamina") {
      CHECK(!found && n.kind == Kind::Checkbox && n.checked);
      CHECK(n.parent == "75010000-0000-0000-0000-000000000005");
      found = true;
    }
    CHECK(found);
    bool foundSlider = false;
    for (const auto& n : *standalone) if (n.name == "EffectsVolume") {
      CHECK(!foundSlider && n.kind == Kind::Slider && n.minimum == 0 && n.value == 1 && n.maximum == 1);
      foundSlider = true;
    }
    CHECK(foundSlider);
    CHECK(std::count_if(standalone->begin(), standalone->end(), [](const Node& n) {
      return n.kind == Kind::ScrollView && n.name == "PauseHelp" && n.contentHeight == 204 && n.scrollY == 0;
    }) == 1);
    CHECK(std::count_if(standalone->begin(), standalone->end(), [](const Node& n) {
      return n.kind == Kind::Dropdown && n.name == "HUDStyle" && n.options.size() == 2;
    }) == 1);
    CHECK(std::count_if(standalone->begin(), standalone->end(), [](const Node& n) {
      return n.kind == Kind::TextInput && n.name == "PlayerName" && n.text == "Player";
    }) == 1);
  }
  std::cout << "Game UI tests passed\n";
}
