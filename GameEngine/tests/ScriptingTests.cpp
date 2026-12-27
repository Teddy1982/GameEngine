#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

#include "../src/scripting/ScriptRuntime.h"
#include "../src/scripting/ScriptBehaviour.h"
#include "../src/scripting/ProjectScripts.h"
#include "../src/scripting/VisualStudioScripts.h"
#include "../src/tools/YamlParserTypes.h"
#include "../src/tools/PrefabAssets.h"
#include "../src/tools/PlayCameras.h"
#include "../src/tools/GroundNavigation.h"
#include "../src/tools/PlaySceneAssets.h"
#include "../src/tools/Camera.h"
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include "../src/editor/ScriptComponentEdits.h"
#include "../src/model/AssimpSettingsContainer.h"
#include "../src/vulkan/InstanceDrawRange.h"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>

std::shared_ptr<AssimpModel> MakeHeadlessAnimatedModel(bool cyclic);

namespace {
using namespace scripting;

#define CHECK(condition) do { if (!(condition)) { \
  std::cerr << __FILE__ << ':' << __LINE__ << " failed: " #condition "\n"; std::exit(1); \
} } while (false)

void TestSceneLightingComposition() {
  const glm::vec4 direction(0, 1, 0, 0);
  const glm::vec3 white(1.0f);
  const auto legacy = composeSceneLighting(direction, white, 0.5f, 0.03f, {});
  CHECK(legacy.lightPos == direction && legacy.lightColor == glm::vec4(0.5f));
  CHECK(legacy.fogDensityAndColor == glm::vec4(0.03f, 0.125f, 0.125f, 0.125f));
  CHECK(glm::vec3(legacy.ambientLight) == glm::vec3(0.05f));
  const auto darkness = composeSceneLighting(direction, white, 0.0f, 0.03f, {});
  CHECK(glm::vec3(darkness.ambientLight) == glm::vec3(0.05f) * 0.1f);

  ScriptEnvironmentOverrides custom{.fogDensity = 0.02f, .mainLightIntensity = 0.8f,
      .fogEnabled = false, .fogColor = glm::vec3(0.25f, 0.5f, 0.75f), .ambientLight = glm::vec3(0.0f)};
  const auto disabled = composeSceneLighting(direction, white, 0.5f, 0.03f, custom);
  CHECK(disabled.lightColor == glm::vec4(0.8f) && disabled.ambientLight == glm::vec4(0.0f));
  CHECK(disabled.fogDensityAndColor == glm::vec4(0.0f, 0.25f, 0.5f, 0.75f));
  custom.fogEnabled = true;
  CHECK(composeSceneLighting(direction, white, 0.5f, 0.03f, custom).fogDensityAndColor.x == 0.02f);
  custom.fogDensity.reset();
  CHECK(composeSceneLighting(direction, white, 0.5f, 0.03f, custom).fogDensityAndColor.x == 0.03f);
  custom.fogDensity = 0.0f;
  CHECK(composeSceneLighting(direction, white, 0.5f, 0.03f, custom).fogDensityAndColor.x == 0.0f);
}

void TestInstanceDrawRanges() {
  std::vector<InstanceDrawRange> ranges;
  for (unsigned mask = 0; mask < 256; ++mask) {
    collectVisibleInstanceRanges(8, [mask](unsigned i) { return (mask & (1u << i)) != 0; }, ranges);
    unsigned recovered = 0, end = 0;
    for (const auto& range : ranges) {
      CHECK(range.instanceCount > 0 && range.firstInstance + range.instanceCount <= 8);
      CHECK(end == 0 || range.firstInstance > end); // Adjacent visible slots must be coalesced.
      end = range.firstInstance + range.instanceCount;
      for (unsigned i = range.firstInstance; i < end; ++i) recovered |= 1u << i;
    }
    CHECK(recovered == mask);
  }
  const unsigned layers[]{0, 0, 31, 31, 2, 31, 0, 32};
  const auto collectWithCamera = [&](LayerMask cameraMask) {
    collectVisibleInstanceRanges(8, [&](unsigned i) { return playModelVisible(i != 2, layers[i], cameraMask); }, ranges);
  };
  collectWithCamera(LayerBit(0) | LayerBit(31));
  CHECK((ranges == std::vector<InstanceDrawRange>{{0,2},{3,1},{5,2}}));
  collectWithCamera(AllGameplayLayers);
  CHECK((ranges == std::vector<InstanceDrawRange>{{0,2},{3,4}}));
  collectWithCamera(0);
  CHECK(ranges.empty());
  collectVisibleInstanceRanges(0, [](unsigned) { CHECK(false); return false; }, ranges);
  CHECK(ranges.empty());
}

void TestStructuredValueCodec() {
  const glm::quat rotation(0, 0, 1, 0);
  const ScriptVariables values{{"Color", ScriptColor{{0.5f,0,1,0.25f}}}, {"Rotation", rotation}, {"Mode", ScriptEnum{-9}}};
  const auto saved = EncodeScriptVariables(values);
  CHECK(saved["Rotation"]["value"][1].as<float>() == 1); // XYZW on disk.
  CHECK(DecodeScriptVariables(YAML::Load(YAML::Dump(saved))) == values);
  CHECK(DecodeScriptVariables(YAML::Load(R"(BadColor: {type: color, value: [1,0,0,2]}
BadQuat: {type: quat, value: [0,0,0,0]}
BadEnum: {type: enum, value: 1.5})")).empty());
  CHECK(!IsValidValue(glm::quat(1,0,0,2)));
  CHECK(!IsValidValue(glm::quat(1,NAN,0,0)));
  const ScriptPropertyMetadata options{.enumLabels={{-9,"Selected"},{20,"Other"}}};
  CHECK(PropertyValueAllowed(ScriptEnum{-9}, &options) && !PropertyValueAllowed(ScriptEnum{10}, &options));
  const ScriptEvent payload{"Color", {}, ScriptColor{{0,1,0,1}}};
  CHECK(payload.GetValue<ScriptColor>() == (ScriptColor{{0,1,0,1}}) && !payload.GetValue<glm::vec4>());
}

void TestNumericValueCodec() {
  static_assert(std::string_view(ValueTypes[4]) == "vec3");
  const auto precise = std::nextafter(1.0, 2.0);
  const ScriptVariables values{{"Exact", precise}, {"Offset", glm::vec2(2,-4)}, {"Tint", glm::vec4(1,2,3,4)}};
  CHECK(DecodeScriptVariables(YAML::Load(YAML::Dump(EncodeScriptVariables(values)))) == values);
  const auto invalid = YAML::Load(R"(BadDouble: {type: double, value: .inf}
BadSize: {type: vec4, value: [1,2,3]}
BadComponent: {type: vec2, value: [1,.nan]}
BadScalar: {type: double, value: abc})");
  CHECK(DecodeScriptVariables(invalid).empty());
  const ScriptPropertyMetadata range{.minimum=0.0, .maximum=1.0};
  CHECK(PropertyValueAllowed(glm::vec4(1), &range));
  CHECK(!PropertyValueAllowed(glm::vec4(0,0,0,2), &range));
  CHECK(!PropertyValueAllowed(glm::vec2(-1,0), &range));
  CHECK(!PropertyValueAllowed(precise, &range));
}

void TestSceneRoundTrip() {
  ExtendedInstanceSettings instance;
  instance.isModelFile = "actor.glb";
  instance.isObjectName = "Test Object";
  instance.isGameplay = {"Player", 31, false};
  const float precise = std::nextafter(12.34567f, 20.0f);
  instance.isScripting.variables = {{"Ready", true}, {"Health", -42}, {"Rate", precise},
      {"Message", std::string("true: # literal")}, {"Empty", std::string{}}, {"Offset", glm::vec3(1, -2, precise)},
      {"Exact", std::nextafter(1.0, 2.0)}, {"Offset2D", glm::vec2(4, 9)}};
  instance.isScripting.components = {{"Example.RotateActor", false, {{"DegreesPerSecond", 12.0f}, {"Tint", glm::vec4(1,2,3,4)}}},
      {"Unavailable.Class", true, {{"Setting", std::string("saved")}}, "My Project"}};
  YAML::Emitter out;
  out << YAML::convert<ExtendedInstanceSettings>::encode(instance);
  CHECK(out.good());
  const auto restored = YAML::Load(out.c_str()).as<ExtendedInstanceSettings>();
  CHECK(restored.isModelFile == instance.isModelFile && restored.isObjectName == instance.isObjectName);
  CHECK(restored.isGameplay.tag == "Player" && restored.isGameplay.layer == 31 && !restored.isGameplay.active);
  CHECK(restored.isScripting.variables == instance.isScripting.variables);
  CHECK(restored.isScripting.components.size() == 2);
  for (std::size_t i = 0; i < restored.isScripting.components.size(); ++i) {
    const auto& original = instance.isScripting.components[i];
    const auto& loaded = restored.isScripting.components[i];
    CHECK(loaded.classId == original.classId);
    CHECK(loaded.enabled == original.enabled);
    CHECK(loaded.project == original.project);
    CHECK(loaded.overrides == original.overrides);
  }
  auto legacy = YAML::convert<ExtendedInstanceSettings>::encode(instance);
  legacy.remove("scripting");
  legacy.remove("gameplay");
  legacy.remove("object-name");
  CHECK(legacy.as<ExtendedInstanceSettings>().isObjectName.empty());
  CHECK(legacy.as<ExtendedInstanceSettings>().isGameplay.empty());
  CHECK(DecodeGameplayObject(YAML::Load("{tag: invalid tag, layer: 50}")).empty());
  CHECK(LayerBit(0) == 1 && LayerBit(31) == 0x80000000u && !LayerBit(32));
  CHECK(legacy.as<ExtendedInstanceSettings>().isScripting.empty());

  const auto partial = DecodeScriptSettings(YAML::Load(R"(
variables:
  Good: {type: bool, value: true}
  Good: {type: bool, value: false}
  1bad: {type: int, value: 3}
  Broken: {type: vec3, value: [1, 2]}
  NotANumber: {type: float, value: .inf}
  Unknown: {type: custom, value: 4}
  BadNumber: {type: int, value: nope}
components:
  - {class: Foo, enabled: [broken]}
  - {class: [broken]}
  - {class: Foo, properties: {Good: {type: int, value: 11}}}
)"));
  CHECK(partial.variables.size() == 1 && std::get<bool>(partial.variables.at("Good")));
  CHECK(partial.components.size() == 1 && partial.components[0].enabled);
  CHECK(std::get<int>(partial.components[0].overrides.at("Good")) == 11);
  const auto future = DecodeScriptSettings(YAML::Load(R"(components:
  - class: Unavailable.Foo
    properties:
      Future: {type: new-type, value: [1, abc], annotation: keep-me}
)"));
  const auto saved = EncodeScriptSettings(future)["components"][0]["properties"]["Future"];
  CHECK(saved["value"][1].as<std::string>() == "abc" && saved["annotation"].as<std::string>() == "keep-me");
}

void TestAssetReferences() {
  using namespace scripting::editor;
  ScriptVariables refs{{"Spawn", PrefabReference{"Props/Crate.prefab"}}, {"Map", SceneReference{"Arena"}},
      {"Cue", AudioAssetReference{"Audio/Beep.WAV"}}, {"Model", ModelAssetReference{"Models/Props/Crate.GLB"}}, {"Icon", TextureAssetReference{"Textures/HUD/Icon.PNG"}}, {"Empty", PrefabReference{}}};
  auto encoded = EncodeScriptVariables(refs);
  CHECK(encoded["Spawn"]["type"].as<std::string>() == "prefab-ref");
  CHECK(encoded["Map"]["type"].as<std::string>() == "scene-ref");
  CHECK(encoded["Cue"]["type"].as<std::string>() == "audio-ref");
  CHECK(encoded["Model"]["type"].as<std::string>() == "model-ref");
  CHECK(encoded["Icon"]["type"].as<std::string>() == "texture-ref");
  CHECK(DecodeScriptVariables(YAML::Load(YAML::Dump(encoded))) == refs);
  encoded["Spawn"]["value"] = "../Crate.prefab";
  encoded["Map"]["value"] = "@entry";
  encoded["Cue"]["value"] = "C:/Music/song.ogg";
  encoded["Model"]["value"] = "Models/../Crate.glb";
  encoded["Icon"]["value"] = "Textures/../Icon.png";
  CHECK(DecodeScriptVariables(encoded).size() == 1);
  CHECK(FromAssetPath<PrefabReference>("Prefabs/Props/Crate.prefab")->path == "Props/Crate.prefab");
  CHECK(FromAssetPath<SceneReference>("Scenes/Arena.scene.yml")->name == "Arena");
  CHECK(FromAssetPath<AudioAssetReference>("Audio/One.ogg")->path == "Audio/One.ogg");
  CHECK(!FromAssetPath<SceneReference>("Scenes/Nested/Arena.scene.yml"));
  CHECK(!FromAssetPath<PrefabReference>("Audio/Crate.prefab"));
  CHECK(!FromAssetPath<AudioAssetReference>("Prefabs/Crate.prefab"));
  CHECK(!FromAssetPath<AudioAssetReference>("Audio/../One.ogg"));
  CHECK(FromAssetPath<ModelAssetReference>("Props/Crate.GLB") == ModelAssetReference{"Props/Crate.GLB"});
  CHECK(!FromAssetPath<ModelAssetReference>("Assets/Icon.png"));
  CHECK(FromAssetPath<TextureAssetReference>("Textures/Icon.JPEG") == TextureAssetReference{"Textures/Icon.JPEG"});
  CHECK(!FromAssetPath<TextureAssetReference>("Textures/font.ttf"));
  CHECK(!FromAssetPath<TextureAssetReference>("Textures/.png"));
  CHECK(!FromAssetPath<TextureAssetReference>("C:/Textures/Icon.png"));
  CHECK(IsValidValue(TextureAssetReference{}));
  constexpr std::uint64_t revision = 7;
  std::string payload(sizeof(revision), '\0');
  std::memcpy(payload.data(), &revision, sizeof(revision));
  payload += "Prefabs/Crate.prefab";
  const auto size = static_cast<int>(payload.size());
  CHECK(DecodeAssetDrag(payload.data(), size, revision) == "Prefabs/Crate.prefab");
  CHECK(DecodeAssetDrag(payload.data(), size, revision + 1).empty());
  CHECK(DecodeAssetDrag(payload.data(), sizeof(revision), revision).empty());
}

void TestHierarchyDragPayload() {
  using namespace scripting::editor;
  const HierarchyDragPayload drag{7, 42, 3}, invalid{0, 42, 3};
  const auto size = static_cast<int>(sizeof(drag));
  CHECK(DecodeHierarchyDrag(&drag, size, 42, 3) == 7);
  CHECK(!DecodeHierarchyDrag(&drag, size, 43, 3));
  CHECK(!DecodeHierarchyDrag(&drag, size, 42, 4));
  CHECK(!DecodeHierarchyDrag(&drag, size - 1, 42, 3));
  CHECK(!DecodeHierarchyDrag(&drag, size + 1, 42, 3));
  CHECK(!DecodeHierarchyDrag(nullptr, size, 42, 3));
  CHECK(!DecodeHierarchyDrag(&invalid, size, 42, 3));
}

void TestSceneObjectIds() {
  using namespace scene_object_ids;
  const std::string keep = "a0b1c2d3-0123-4567-89ab-cdef01234567";
  const std::string duplicate = "f0b1c2d3-0123-4567-89ab-cdef01234567";
  const std::string upper = "F0B1C2D3-0123-4567-89AB-CDEF01234567";
  CHECK(Canonical(upper) == duplicate);
  CHECK(Canonical("00000000-0000-0000-0000-000000000000").empty());
  CHECK(Canonical("a0b1c2d3_0123-4567-89ab-cdef01234567").empty());
  CHECK(Canonical(keep + "\n").empty());
  CHECK(Canonical(New()).size() == 36);
  std::vector<ExtendedInstanceSettings> authored(5);
  authored[0].isSceneObjectId = duplicate;
  authored[1].isSceneObjectId = keep;
  authored[2].isSceneObjectId = upper;
  authored[3].isSceneObjectId = "bad";
  CHECK(Repair(authored) == 4 && authored[1].isSceneObjectId == keep);
  std::set<std::string> unique;
  for (auto& object : authored) {
    object.isModelFile = "model.glb";
    CHECK(object.isSceneObjectId != duplicate && unique.insert(object.isSceneObjectId).second);
    auto node = YAML::convert<ExtendedInstanceSettings>::encode(object);
    CHECK(YAML::Load(YAML::Dump(node)).as<ExtendedInstanceSettings>().isSceneObjectId == object.isSceneObjectId);
    // .acfg uses the direct field emitter, unlike a Play scene/prefab Node.
    YAML::Emitter writer;
    writer << YAML::BeginMap << YAML::Key << "model-file" << YAML::Value << object.isModelFile;
    YAML::EmitSceneObjectIds(writer, object);
    writer << YAML::EndMap;
    CHECK(writer.good() && YAML::Load(writer.c_str())["object-id"].as<std::string>() == object.isSceneObjectId);
    node["object-id"] = YAML::Load("[legacy, invalid]");
    CHECK(node.as<ExtendedInstanceSettings>().isSceneObjectId.empty());
    node.remove("object-id");
    CHECK(node.as<ExtendedInstanceSettings>().isSceneObjectId.empty());
  }
  std::reverse(authored.begin(), authored.end());
  CHECK(Repair(authored) == 0 && authored[3].isSceneObjectId == keep);
  auto model = std::make_shared<AssimpModel>();
  AssimpInstance original(model), copy(model), spawned(model);
  CHECK(!original.initializeSceneObjectId("bad") && original.initializeSceneObjectId(keep));
  CHECK(copy.initializeSceneObjectId(New()) && !copy.initializeSceneObjectId(keep));
  auto settings = original.getInstanceSettings();
  settings.isObjectName = "Renamed";
  original.setInstanceSettings(settings);
  copy.setInstanceSettings(settings);
  spawned.setInstanceSettings(settings);
  CHECK(original.getSceneObjectId() == keep && original.getInstanceSettings().isObjectName == "Renamed");
  CHECK(!copy.getSceneObjectId().empty() && copy.getSceneObjectId() != keep);
  CHECK(spawned.getSceneObjectId().empty() && spawned.getInstanceSettings().isSceneObjectId.empty());
}

void TestSubtreePoseEdit() {
  auto model = std::make_shared<AssimpModel>();
  auto root = std::make_shared<AssimpInstance>(model, glm::vec3(1,0,0));
  auto child = std::make_shared<AssimpInstance>(model, glm::vec3(3,0,0));
  auto leaf = std::make_shared<AssimpInstance>(model, glm::vec3(4,0,0));
  auto other = std::make_shared<AssimpInstance>(model, glm::vec3(8,0,0));
  for (const auto& instance : {root, child, leaf, other}) CHECK(instance->initializeSceneObjectId(scene_object_ids::New()));
  const auto attach = [](const auto& child, const auto& parent) {
    auto s = child->getInstanceSettings(); s.isSceneParentId = parent->getSceneObjectId(); child->setInstanceSettings(s);
  };
  attach(child, root); attach(leaf, child);
  const std::vector<std::shared_ptr<AssimpInstance>> scene{leaf, other, child, root};
  AssimpSettingsContainer history(nullptr);
  history.getInstanceEditModeCallbackFunction = [] { return instanceEditMode::move; };
  history.setInstanceEditModeCallbackFunction = [](instanceEditMode) {};
  history.getSelectedInstanceCallbackFunction = [] { return 1; };
  history.setSelectedInstanceCallbackFunction = [](int) {};
  const auto closeTo = [](glm::vec3 a, glm::vec3 b) { return glm::length(a - b) < 1e-4f; };
  const auto source = PoseEditSource::Viewport;
  CHECK(history.beginPoseEdit(source, root, scene));
  CHECK(!history.beginPoseEdit(PoseEditSource::Inspector, child, scene));
  CHECK(!history.previewPoseEdit(source, *child, {{}, {}, 1}));
  CHECK(history.previewPoseEdit(source, *root, {{2,0,0}, {0,0,0}, 1}));
  CHECK(closeTo(leaf->getWorldPosition(), {5,0,0}));
  CHECK(history.previewPoseEdit(source, *root, {{1,1,0}, {0,0,90}, 2}));
  CHECK(closeTo(child->getWorldPosition(), {1,5,0}) && closeTo(leaf->getWorldPosition(), {1,7,0}));
  CHECK(closeTo(child->getRotation(), {0,0,90}) && leaf->getScale() == 2);
  CHECK(!history.previewPoseEdit(source, *root, {{1,1,0}, {0,0,90}, std::numeric_limits<float>::max()}));
  CHECK(root->getScale() == 2 && closeTo(leaf->getWorldPosition(), {1,7,0}));
  CHECK(history.finishPoseEdit(source) && history.getUndoSize() == 1);
  leaf->setObjectName("Keep me");
  history.undo();
  CHECK(closeTo(root->getWorldPosition(), {1,0,0}) && closeTo(child->getWorldPosition(), {3,0,0}) && closeTo(leaf->getWorldPosition(), {4,0,0}));
  CHECK(closeTo(leaf->getRotation(), {0,0,0}) && leaf->getScale() == 1);
  history.redo();
  CHECK(closeTo(leaf->getWorldPosition(), {1,7,0}) && closeTo(other->getWorldPosition(), {8,0,0}));
  CHECK(leaf->getSceneParentId() == child->getSceneObjectId() && leaf->getInstanceSettings().isObjectName == "Keep me");
  CHECK(history.beginPoseEdit(source, child, scene));
  CHECK(history.previewPoseEdit(source, *child, {{2,5,0}, child->getRotation(), 2}));
  CHECK(closeTo(leaf->getWorldPosition(), {2,7,0}) && closeTo(root->getWorldPosition(), {1,1,0}));
  CHECK(history.finishPoseEdit());
  CHECK(history.beginPoseEdit(source, root, scene) && !history.finishPoseEdit());
  CHECK(history.getUndoSize() == 2);
}

void TestInspectorUndo() {
  using namespace scripting::editor;
  const auto instance = std::make_shared<AssimpInstance>(std::make_shared<AssimpModel>());
  const auto objectId = scene_object_ids::New();
  CHECK(instance->initializeSceneObjectId(objectId));
  AssimpSettingsContainer history(instance);
  history.getInstanceEditModeCallbackFunction = [] { return instanceEditMode::move; };
  history.setInstanceEditModeCallbackFunction = [](instanceEditMode) {};
  history.getSelectedInstanceCallbackFunction = [] { return 1; };
  history.setSelectedInstanceCallbackFunction = [](int) {};
  auto initial = instance->getInstanceSettings();
  initial.isScripting.components = {{"Current", true, {{"Known", 33}, {"Legacy", 11}}},
      {"Other", true, {{"Known", std::string("keep")}}, "Other Project", {{"Future", "{type: custom, value: 42}"}}}};
  instance->setInstanceSettings(initial);
  const ScriptClass type{"Current", {{"Known", 1}}, nullptr};
  const auto snapshot = [&] { return YAML::Dump(EncodeScriptSettings(instance->getScriptSettings())); };
  const auto verify = [&](std::size_t slot, SlotEdit op, auto validate) {
    const auto oldCount = history.getUndoSize();
    const auto before = instance->getInstanceSettings();
    const auto oldState = snapshot();
    auto after = before;
    CHECK(EditSlot(after.isScripting, slot, op, &type));
    instance->setInstanceSettings(after);
    history.applyEditInstanceSettings(instance, after, before);
    CHECK(history.getUndoSize() == oldCount + 1);
    const auto newState = snapshot();
    CHECK(newState != oldState);
    validate(instance->getScriptSettings().components);
    history.undo(); CHECK(instance->getSceneObjectId() == objectId && snapshot() == oldState && history.getUndoSize() == oldCount);
    history.redo(); CHECK(instance->getSceneObjectId() == objectId && snapshot() == newState && history.getUndoSize() == oldCount + 1);
  };
  {
    const auto before = instance->getInstanceSettings();
    auto after = before;
    after.isScriptNavigation = {4, 0.25f, 60, 10, 180};
    const auto scriptState = snapshot();
    instance->setInstanceSettings(after);
    history.applyEditInstanceSettings(instance, after, before);
    history.undo(); CHECK(instance->getScriptNavigationSettings() == before.isScriptNavigation);
    history.redo(); CHECK(instance->getScriptNavigationSettings() == after.isScriptNavigation);
    CHECK(snapshot() == scriptState && instance->getSceneObjectId() == objectId);
  }
  verify(0, SlotEdit::Disable, [](const auto& slots) { CHECK(!slots[0].enabled && slots[1].enabled); });
  verify(0, SlotEdit::MoveDown, [](const auto& slots) { CHECK(slots[0].classId == "Other" && slots[1].classId == "Current"); });
  verify(1, SlotEdit::ResetKnown, [](const auto& slots) {
    CHECK(slots[0].overrides.contains("Known") && slots[0].opaqueOverrides.contains("Future"));
    CHECK(!slots[1].overrides.contains("Known") && slots[1].overrides.contains("Legacy"));
  });
  verify(1, SlotEdit::Remove, [](const auto& slots) { CHECK(slots.size() == 1 && slots[0].classId == "Other"); });
  const auto added = std::make_shared<AssimpInstance>(instance->getModel());
  const auto newId = scene_object_ids::New();
  CHECK(added->initializeSceneObjectId(newId));
  std::shared_ptr<AssimpInstance> inScene = added;
  history.instanceDeleteCallbackFunction = [&](const auto& owner, bool) { CHECK(owner == inScene); inScene.reset(); };
  history.instanceAddExistingCallbackFunction = [&](const auto& owner, int, int) { CHECK(!inScene); inScene = owner; };
  history.applyNewInstance(added, 2, 1);
  history.undo(); CHECK(!inScene);
  history.redo(); CHECK(inScene == added && inScene->getSceneObjectId() == newId);
  const auto beforeReference = instance->getInstanceSettings();
  auto afterReference = beforeReference;
  const GameObjectReference reference{inScene->getSceneObjectId()};
  afterReference.isScripting.variables["Target"] = reference;
  afterReference.isScripting.components.front().overrides["Anchor"] = reference;
  instance->setInstanceSettings(afterReference);
  history.applyEditInstanceSettings(instance, afterReference, beforeReference);
  history.undo(); CHECK(instance->getScriptSettings().variables.empty());
  CHECK(!instance->getScriptSettings().components.front().overrides.contains("Anchor"));
  history.redo(); CHECK(instance->getScriptSettings().variables.at("Target") == ScriptValue(reference));
  CHECK(instance->getScriptSettings().components.front().overrides.at("Anchor") == ScriptValue(reference));
  const AttachmentTarget queued{"project", "Current", 1, 2, 3, 4};
  CHECK(queued.Matches("project", 1, 2, 3));
  CHECK(!queued.Matches("project", 1, 2, 0)); // deleted object
  CHECK(!queued.Matches("project", 5, 2, 3)); // scene replaced
  CHECK(!queued.Matches("project", 1, 6, 3)); // project switched away and back
  CHECK(!queued.Matches("other", 1, 2, 3));
}

struct TestActorState {
  glm::vec3 location{0.0f};
  glm::vec3 rotation{0.0f};
  float scale = 1.0f;
  std::vector<std::string> events;
  bool canMove = true, hierarchyChild = false, navSupported = false, navOwned = false;
  bool grounded = false, persistenceSupported = false;
  unsigned navClearanceChecks = 0;
  std::string audioAsset;
  std::optional<glm::vec3> audioPosition;
  std::string animationName;
  glm::vec3 impulse{0};
  bool modelVisible = true;
  glm::vec3 materialColor{1.0f};
  float effectsVolume = 1.f;
};

class TestActor final : public ScriptActor {
public:
  explicit TestActor(TestActorState& state) : mState(state) {}
  glm::vec3 GetLocation() const override { return mState.location; }
  glm::vec3 GetRotation() const override { return mState.rotation; }
  float GetScale() const override { return mState.scale; }
  bool SetScale(float value) override { mState.scale = value; return true; }
  bool SetLocation(glm::vec3 location) override {
    if (!mState.canMove) return false;
    mState.location = location;
    return true;
  }
  bool SetRotation(glm::vec3 rotation) override { mState.rotation = rotation; return true; }
  bool EmitAudioEvent(std::string_view event) override { mState.events.emplace_back(event); return true; }
  std::optional<ScriptBonePose> BonePose(std::string_view name) const override {
    return animated ? animated->getScriptBonePose(name) : std::nullopt;
  }
  std::shared_ptr<AssimpInstance> animated;
  bool PlayNamedAnimation(std::string_view name, bool loop, float transition) override {
    if (loop || transition != 0) return false;
    mState.animationName = name;
    return true;
  }
  bool ApplyAudioCommand(const detail::AudioCommand& command) override {
    if (command.op != detail::AudioOp::BusVolume || command.bus != ScriptAudioBus::Effects) return false;
    mState.effectsVolume = command.value;
    return true;
  }
  std::optional<float> AudioBusVolume(ScriptAudioBus bus) const override {
    if (bus == ScriptAudioBus::Effects) return mState.effectsVolume;
    return {};
  }
  bool PlayAudioOneShot(std::string_view asset, std::optional<glm::vec3> at, ScriptAudioBus bus) override {
    if (bus != ScriptAudioBus::Effects) return false;
    mState.audioAsset = asset;
    mState.audioPosition = at;
    return true;
  }
  bool SupportsHierarchy() const override { return mState.canMove; }
  bool SupportsScenePersistence() const override { return mState.persistenceSupported; }
  bool SupportsNavigation() const override { return mState.navSupported; }
  void SetNavigationOwnership(bool value) noexcept override { mState.navOwned = value; }
  bool SupportsNavigationTurning() const override { return mState.navSupported; }
  bool NavigationSegmentClear(glm::vec3, glm::vec3, bool) const override {
    ++mState.navClearanceChecks;
    return mState.navOwned;
  }
  bool TryMoveNavigation(glm::vec3 at, std::optional<float> yaw) override {
    if (!mState.navOwned || !SetLocation(at)) return false;
    if (yaw) mState.rotation.y = *yaw;
    return true;
  }
  bool IsGrounded(float) const override { return mState.grounded; }
  bool IsModelVisible() const override { return mState.modelVisible; }
  bool SetModelVisible(bool visible) override { mState.modelVisible = visible; return true; }
  std::optional<glm::vec3> MaterialColor() const override { return mState.materialColor; }
  bool SetMaterialColor(glm::vec3 tint) override { mState.materialColor = tint; return true; }
  void RestoreModelAppearance() noexcept override {
    mState.modelVisible = true;
    mState.materialColor = glm::vec3(1);
  }
  bool ApplyBodyCommand(const detail::BodyCommand& command) override {
    if (command.op != detail::BodyOp::Impulse) return false;
    mState.impulse += command.vector;
    return true;
  }
  void SetHierarchyChild(bool child) noexcept override { mState.hierarchyChild = child; }
  void SetHierarchyPose(const ScriptObjectTransform& pose) noexcept override {
    mState.location = pose.position; mState.rotation = pose.rotation; mState.scale = pose.scale;
  }
private:
  TestActorState& mState;
};

struct UIProbe final : ScriptBehaviour {
  static inline UIId button, checkbox, slider, stale;
  static inline int calls;
  static inline std::vector<bool> changes;
  static inline std::vector<float> sliderChanges;
  static inline std::vector<std::pair<std::string, UIId>> pointerEvents;
  void OnStart(ScriptContext& ctx) override {
    auto ui = ctx.UI();
    button = ui.Find("Resume");
    CHECK(button && !ui.Find("Duplicate"));
    CHECK(ui.Resolve("ef000000-0000-0000-0000-000000000002") == button);
    CHECK(ui.SubscribeButton(button) && ui.SetUIText(button, "Continue"));
    CHECK(ui.GetUIText(button) == "Continue" && !ui.SetUIProgressBarValue(button, 10));
    CHECK(!ui.SetUIColor(button, glm::vec4(NAN)) && !ui.SetUISize(button, {-1,1}));
    const auto icon = ui.Find("Icon");
    const TextureAssetReference resident{"Textures/Icon.png"};
    CHECK(icon && ui.SetImage(icon, resident));
    CHECK(!ui.SetImage(icon, TextureAssetReference{"../Icon.png"}));
    CHECK(!ui.SetImage(icon, TextureAssetReference{"Textures/Missing.png"}));
    CHECK(!ui.SetImage(button, resident));
    CHECK(ui.SetImage(icon, TextureAssetReference{}) && ui.SetImage(icon, resident));
    checkbox = ui.Find("Toggle");
    CHECK(!ui.SubscribePointer(icon) && !ui.SubscribePointer({}));
    CHECK(ui.SubscribePointer(button) && ui.SubscribePointer(checkbox) && ui.SubscribePointer(checkbox));
    CHECK(checkbox && ui.GetChecked(checkbox) == false && ui.SetChecked(checkbox, true));
    CHECK(ui.GetChecked(checkbox) == true && ui.SetUIText(checkbox, "Enable HUD"));
    CHECK(ui.GetUIText(checkbox) == "Enable HUD" && ui.SetChecked(checkbox, false));
    CHECK(!ui.GetChecked(button) && !ui.SetChecked(button, false) && !ui.SubscribeValueChanged(button));
    CHECK(!ui.SubscribeButton(checkbox) && ui.SubscribeValueChanged(checkbox) && ui.SubscribeValueChanged(checkbox));
    slider = ui.Find("Range");
    CHECK(slider && ui.SubscribeValueChanged(slider) && !ui.SubscribeButton(slider));
    CHECK(!ui.GetSliderValue(checkbox) && !ui.SetSliderValue(checkbox, 0));
    CHECK(ui.SetSliderValue(slider, -2) && ui.GetSliderValue(slider) == -2);
    CHECK(!ui.SetSliderValue(slider, -3) && !ui.SetSliderValue(slider, NAN));
    CHECK(ui.GetSliderValue(slider) == -2);
    CHECK(!ui.SetFocus({}) && !ui.SetFocus(icon));
    CHECK(ui.SetFocus(checkbox));
    CHECK(ui.SetUIEnabled(slider, false) && !ui.SetFocus(slider) && ui.SetUIEnabled(slider, true));
    CHECK(ui.SetUIVisible(checkbox, false) && !ui.SetFocus(checkbox) && ui.SetUIVisible(checkbox, true));
    if (stale) CHECK(!ui.SubscribePointer(stale));
    if (stale) CHECK(!ui.GetSliderValue(stale) && !ui.SetSliderValue(stale, 0) && !ui.SetFocus(stale));
    if (stale) CHECK(!ui.SetUIText(stale, "stale") && !ui.SetImage(stale, resident) &&
        !ui.GetChecked(stale) && !ui.SetChecked(stale, true) && !ui.SubscribeValueChanged(stale));
    ctx.Time().PauseGame();
  }
  void OnEvent(ScriptContext& ctx, const ScriptEvent& e) override {
    if (e.name == UIPointerEnter || e.name == UIPointerExit) {
      CHECK(!e.value && !e.sender && (e.ui == checkbox || e.ui == button));
      pointerEvents.emplace_back(e.name, e.ui);
      if (e.name == UIPointerExit && e.ui == button) {
        CHECK(ctx.UI().SubscribePointer(button, false));
        CHECK(!ctx.UI().SubscribePointer(button, false)); // Button-click interest must survive.
      }
      return;
    }
    if (e.name == UIValueChanged && e.ui == slider) {
      CHECK(e.GetValue<float>() && !e.sender && ctx.UI().GetSliderValue(slider) == e.GetValue<float>());
      sliderChanges.push_back(*e.GetValue<float>());
      return;
    }
    if (e.name == UIValueChanged) {
      CHECK(e.ui == checkbox && !e.sender);
      CHECK(e.GetValue<bool>() && ctx.UI().GetChecked(checkbox) == e.GetValue<bool>());
      changes.push_back(*e.GetValue<bool>());
      if (changes.size() == 2) CHECK(ctx.UI().SubscribeValueChanged(checkbox, false));
      return;
    }
    CHECK(e.name == UIButtonClick && e.ui == button && !e.sender);
    CHECK(e.GetValue<std::string>() == "ef000000-0000-0000-0000-000000000002");
    ++calls;
    ctx.Time().ResumeGame();
  }
};

struct TextInputProbe : ScriptBehaviour {
  static inline UIId stale;
  static inline std::vector<std::pair<std::string, std::string>> events;
  UIId field;
  void OnStart(ScriptContext& ctx) override {
    auto ui = ctx.UI();
    field = ui.Find("Field");
    CHECK(field && ui.SubscribeSubmit(field) && ui.SubscribeValueChanged(field));
    CHECK(!ui.SubscribeSubmit(ui.Find("Other")) && !ui.SubscribeButton(field));
    CHECK(ui.SetUIText(field, "A") && !ui.SetUIText(field, "B\nC") && !ui.SetUIText(field, "\xc3"));
    CHECK(!ui.SetUIText(field, std::string(game_ui::MaxInputBytes + 1, 'x')) && ui.GetUIText(field) == "A");
    if (stale) CHECK(!ui.GetUIText(stale) && !ui.SubscribeSubmit(stale));
    stale = field;
    ctx.Time().PauseGame();
  }
  void OnEvent(ScriptContext& ctx, const ScriptEvent& e) override {
    CHECK(e.ui == field && !e.sender && e.GetValue<std::string>() && ctx.UI().GetUIText(field) == e.GetValue<std::string>());
    events.emplace_back(e.name, *e.GetValue<std::string>());
    if (e.name == UISubmit && e.GetValue<std::string>() == "A!B") CHECK(ctx.UI().SubscribeSubmit(field, false));
  }
};

struct DropdownProbe : ScriptBehaviour {
  static inline std::vector<int> changes;
  UIId id;
  void OnStart(ScriptContext& ctx) override {
    auto ui = ctx.UI();
    id = ui.Find("Choice");
    CHECK(id && ui.GetDropdownOption(id) == 0 && ui.SubscribeValueChanged(id));
    CHECK(!ui.SubscribeButton(id) && !ui.SetDropdownOption(id, -1) && !ui.SetDropdownOption(id, 2));
    CHECK(ui.SetDropdownOption(id, 1) && ui.GetDropdownOption(id) == 1);
    ctx.Time().PauseGame();
  }
  void OnEvent(ScriptContext& ctx, const ScriptEvent& event) override {
    CHECK(event.name == UIValueChanged && event.ui == id && event.GetValue<int>() &&
          ctx.UI().GetDropdownOption(id) == event.GetValue<int>());
    changes.push_back(*event.GetValue<int>());
  }
};

void TestUIDropdown() {
  game_ui::Document doc(2);
  doc[0].id = "ef000000-0000-0000-0000-000000000001"; doc[0].name = "Canvas"; doc[0].kind = game_ui::Kind::Canvas;
  doc[1].id = "ef000000-0000-0000-0000-000000000002"; doc[1].parent = doc[0].id; doc[1].name = "Choice";
  doc[1].kind = game_ui::Kind::Dropdown; doc[1].options = {"One", "Two"};
  ScriptRegistry registry;
  CHECK(registry.Register<DropdownProbe>("DropdownProbe", "DropdownProbe"));
  TestActorState actor;
  const auto bindings = [&] {
    ScriptBinding b{&actor, std::make_unique<TestActor>(actor), {}};
    b.settings.components.push_back({"DropdownProbe", true, {}});
    std::vector<ScriptBinding> result; result.push_back(std::move(b)); return result;
  };
  ScriptWorld world; world.ui = &doc;
  ScriptRuntime rt;
  rt.Start(registry, bindings(), {}, {}, world);
  rt.Tick(0.01f);
  CHECK(rt.IsPaused() && doc[1].selectedOption == 1 && DropdownProbe::changes.empty());
  CHECK(!rt.QueueUIDropdownOption(doc[0].id, 0) && !rt.QueueUIDropdownOption(doc[1].id, -1) && !rt.QueueUIDropdownOption(doc[1].id, 2));
  CHECK(rt.QueueUIDropdownOption(doc[1].id, 1) && rt.QueueUIDropdownOption(doc[1].id, 0) && rt.QueueUIDropdownOption(doc[1].id, 1));
  CHECK(doc[1].selectedOption == 1 && DropdownProbe::changes.empty());
  rt.DispatchUIEvents(); CHECK((DropdownProbe::changes == std::vector<int>{0, 1}));
  CHECK(rt.QueueUIDropdownOption(doc[1].id, 0));
  doc[0].enabled = false;
  rt.DispatchUIEvents(); CHECK(doc[1].selectedOption == 1 && DropdownProbe::changes.size() == 2);
  doc[0].enabled = true;
  CHECK(rt.QueueUIDropdownOption(doc[1].id, 0));
  rt.Stop(); rt.DispatchUIEvents(); CHECK(doc[1].selectedOption == 1 && DropdownProbe::changes.size() == 2);
}

struct ScrollProbe : ScriptBehaviour {
  static inline UIId stale;
  static inline int stage = 0;
  UIId id;
  void OnStart(ScriptContext& ctx) override {
    auto ui = ctx.UI();
    id = ui.Find("View"); CHECK(id);
    if (stale) CHECK(!ui.GetScrollY(stale) && !ui.SetScrollY(stale, 0));
    CHECK(!ui.GetScrollY(id) && !ui.GetScrollMaxY(id) && !ui.SetScrollY(id, 12));
    stale = id;
  }
  void OnUpdate(ScriptContext& ctx, float) override {
    auto ui = ctx.UI();
    switch (++stage) {
      case 1:
        CHECK(!ui.GetScrollY(ui.Find("Canvas")) && !ui.SetScrollY(ui.Find("Canvas"), 4));
        CHECK(ui.GetScrollMaxY(id) == 240 && ui.GetScrollY(id) == 0);
        CHECK(!ui.SubscribeValueChanged(id));
        CHECK(!ui.SetScrollY(id, std::numeric_limits<float>::infinity()));
        CHECK(!ui.SetScrollY(id, std::numeric_limits<float>::quiet_NaN()));
        CHECK(ui.SetScrollY(id, 1000) && ui.GetScrollY(id) == 240);
        CHECK(ui.SetScrollY(id, -1) && ui.GetScrollY(id) == 0);
        CHECK(ui.SetScrollY(id, 75) && ui.GetScrollY(id) == 75);
        break;
      case 2: CHECK(ui.GetScrollY(id) == 75 && !ui.SetScrollY(id, 20)); break;
      case 3:
        CHECK(ui.SetUISize(id, {180, 400}) && ui.GetScrollMaxY(id) == 0 && ui.GetScrollY(id) == 0);
        CHECK(ui.SetScrollY(id, 80) && ui.GetScrollY(id) == 0);
        CHECK(ui.SetUIVisible(id, false) && !ui.GetScrollY(id) && !ui.SetScrollY(id, 10));
        break;
    }
  }
};

void TestUIScroll() {
  game_ui::Document doc(2);
  doc[0].id = "ef000000-0000-0000-0000-000000000001"; doc[0].name = "Canvas"; doc[0].kind = game_ui::Kind::Canvas;
  doc[1].id = "ef000000-0000-0000-0000-000000000002"; doc[1].name = "View"; doc[1].parent = doc[0].id;
  doc[1].kind = game_ui::Kind::ScrollView; doc[1].contentHeight = 330; doc[1].transform.size = {180, 90};
  ScriptRegistry registry;
  CHECK(registry.Register<ScrollProbe>("ScrollProbe", "ScrollProbe"));
  TestActorState actor;
  const auto bindings = [&] {
    ScriptBinding b{&actor, std::make_unique<TestActor>(actor), {}};
    b.settings.components.push_back({"ScrollProbe", true, {}});
    std::vector<ScriptBinding> result; result.push_back(std::move(b)); return result;
  };
  bool laidOut = false, captured = false;
  ScriptWorld world; world.ui = &doc;
  world.uiScrollViewport = [&](bool writing) -> std::optional<game_ui::Rect> {
    if (!laidOut || (writing && captured)) return {};
    return game_ui::Rect{{0,0},{960,540}};
  };
  ScriptRuntime rt;
  rt.Start(registry, bindings(), {}, {}, world);
  laidOut = true;
  rt.Tick(0.01f); CHECK(doc[1].scrollY == 75);
  captured = true;
  rt.Tick(0.01f); CHECK(doc[1].scrollY == 75);
  captured = false;
  rt.Tick(0.01f); CHECK(doc[1].scrollY == 0 && !doc[1].visible);
  laidOut = false;
  rt.Start(registry, bindings(), {}, {}, world);
  rt.Stop();
}

void TestUITextInput() {
  using A = ScriptRuntime::UITextAction;
  game_ui::Document doc(3);
  for (int i = 0; i < 3; ++i) doc[i].id = "ef000000-0000-0000-0000-00000000000" + std::to_string(i + 1);
  doc[0].name = "Canvas"; doc[0].kind = game_ui::Kind::Canvas;
  doc[1].name = "Field"; doc[1].kind = game_ui::Kind::TextInput; doc[1].parent = doc[0].id;
  doc[2].name = "Other"; doc[2].kind = game_ui::Kind::Text; doc[2].parent = doc[0].id;
  CHECK(game_ui::Validate(doc));
  ScriptRegistry registry;
  CHECK(registry.Register<TextInputProbe>("TextInputProbe", "TextInputProbe"));
  TestActorState actor;
  const auto bindings = [&] {
    ScriptBinding b{&actor, std::make_unique<TestActor>(actor), {}};
    b.settings.components.push_back({"TextInputProbe", true, {}});
    std::vector<ScriptBinding> result; result.push_back(std::move(b)); return result;
  };
  ScriptWorld world; world.ui = &doc;
  std::string clipboard;
  unsigned reads = 0, writes = 0;
  world.readUIClipboard = [&] { ++reads; return clipboard; };
  bool clipboardWritable = true;
  world.writeUIClipboard = [&](std::string_view selected) {
    ++writes;
    if (!clipboardWritable) return false;
    clipboard = selected;
    return true;
  };
  ScriptRuntime rt;
  rt.Start(registry, bindings(), {}, {}, world);
  rt.Tick(0.01f); CHECK(rt.IsPaused());
  CHECK(!rt.QueueUITextAction(doc[2].id, A::Submit) && !rt.QueueUITextAction(doc[1].id, A::Append, U'\n'));
  CHECK(rt.QueueUITextAction(doc[1].id, A::Append, U'\u00fc') && rt.QueueUITextAction(doc[1].id, A::Submit) &&
      rt.QueueUITextAction(doc[1].id, A::Backspace));
  auto& events = TextInputProbe::events;
  CHECK(doc[1].text == "A" && events.empty());
  rt.DispatchUIEvents();
  CHECK((events == std::vector<std::pair<std::string, std::string>>{
      {"UI.ValueChanged", "A\xc3\xbc"}, {"UI.Submit", "A\xc3\xbc"}, {"UI.ValueChanged", "A"}}));
  CHECK(rt.QueueUITextAction(doc[1].id, A::Backspace)); doc[0].enabled = false;
  rt.DispatchUIEvents(); CHECK(doc[1].text == "A" && events.size() == 3);
  doc[0].enabled = true;
  doc[1].text.assign(game_ui::MaxInputBytes - 1, 'x');
  CHECK(rt.QueueUITextAction(doc[1].id, A::Append, U'\u00fc')); rt.DispatchUIEvents();
  CHECK(doc[1].text.size() == game_ui::MaxInputBytes - 1 && events.size() == 3);
  doc[1].text = "A\xc3\xbc" "B";
  const auto queue = [&](A action, char32_t character = 0) { return rt.QueueUITextAction(doc[1].id, action, character); };
  CHECK(queue(A::Home) && queue(A::Right) && queue(A::Delete) && queue(A::Append, U'!') &&
      queue(A::End) && queue(A::Left) && queue(A::Submit) && queue(A::Submit));
  rt.DispatchUIEvents();
  CHECK(doc[1].text == "A!B" && doc[1].textSelection.caret == 2 && events.size() == 6);
  CHECK((std::vector(events.begin() + 3, events.end()) == std::vector<std::pair<std::string, std::string>>{
      {"UI.ValueChanged", "AB"}, {"UI.ValueChanged", "A!B"}, {"UI.Submit", "A!B"}}));
  CHECK(queue(A::Home) && rt.QueueUITextAction(doc[1].id, A::Right, 0, true) && queue(A::Copy) &&
      queue(A::End) && queue(A::Paste));
  CHECK(reads == 0 && writes == 0);
  rt.DispatchUIEvents();
  CHECK(reads == 1 && writes == 1 && clipboard == "A" && doc[1].text == "A!BA" && events.size() == 7);
  clipboard = std::string(game_ui::MaxInputBytes + 1, 'x');
  CHECK(queue(A::SelectAll) && queue(A::Paste));
  rt.DispatchUIEvents();
  CHECK(reads == 2 && game_ui::SelectedInputText(doc[1].text, doc[1].textSelection) == "A!BA" && events.size() == 7);
  CHECK(queue(A::Copy)); doc[0].visible = false;
  rt.DispatchUIEvents(); CHECK(writes == 1);
  doc[0].visible = true;
  // Cutting an empty selection doesn't touch the clipboard or delete a neighboring scalar.
  CHECK(queue(A::Home) && queue(A::Cut));
  rt.DispatchUIEvents(); CHECK(writes == 1 && doc[1].text == "A!BA" && events.size() == 7);
  doc[1].text = "A\xc3\xbc" "B";
  clipboard = "old"; clipboardWritable = false;
  CHECK(queue(A::Home) && queue(A::Right) && rt.QueueUITextAction(doc[1].id, A::Right, 0, true) && queue(A::Cut));
  rt.DispatchUIEvents();
  CHECK(writes == 2 && clipboard == "old" && doc[1].text == "A\xc3\xbc" "B" && events.size() == 7);
  CHECK(game_ui::SelectedInputText(doc[1].text, doc[1].textSelection) == "\xc3\xbc");
  clipboardWritable = true;
  CHECK(queue(A::Cut) && queue(A::Paste));
  rt.DispatchUIEvents();
  CHECK(writes == 3 && reads == 3 && clipboard == "\xc3\xbc" && doc[1].text == "A\xc3\xbc" "B");
  CHECK(doc[1].textSelection.caret == 3 && !doc[1].textSelection.anchor);
  CHECK((std::vector(events.begin() + 7, events.end()) == std::vector<std::pair<std::string, std::string>>{
      {"UI.ValueChanged", "AB"}, {"UI.ValueChanged", "A\xc3\xbc" "B"}}));
  CHECK(queue(A::SelectAll) && queue(A::Cut) && queue(A::Paste));
  rt.Start(registry, bindings(), {}, {}, world);
  rt.DispatchUIEvents();
  CHECK(doc[1].text == "A" && !doc[1].textSelection.caret && !doc[1].textSelection.anchor &&
      events.size() == 9 && reads == 3 && writes == 3);
  rt.Stop();
}

void TestUIScripting() {
  game_ui::Document doc(4);
  doc[0].id = "ef000000-0000-0000-0000-000000000001"; doc[0].name = "Canvas"; doc[0].kind = game_ui::Kind::Canvas;
  doc[1].id = "ef000000-0000-0000-0000-000000000002"; doc[1].name = "Resume";
  doc[1].parent = doc[0].id; doc[1].kind = game_ui::Kind::Button;
  for (int i = 2; i < 4; ++i) {
    doc[i].id = "ef000000-0000-0000-0000-00000000000" + std::to_string(i + 1);
    doc[i].parent = doc[0].id; doc[i].name = "Duplicate";
  }
  doc[2].kind = game_ui::Kind::ProgressBar;
  doc[2].progressBinding = game_ui::ProgressBinding{"ef000000-0000-0000-0000-000000000005", "Health", "MaxHealth"};
  doc.push_back({});
  doc.back().id = "ef000000-0000-0000-0000-000000000006";
  doc.back().parent = doc[0].id; doc.back().name = "Icon"; doc.back().kind = game_ui::Kind::Image;
  doc.push_back({});
  doc.back().id = "ef000000-0000-0000-0000-000000000007";
  doc.back().parent = doc[0].id; doc.back().name = "Toggle"; doc.back().kind = game_ui::Kind::Checkbox;
  doc.push_back({});
  doc.back().id = "ef000000-0000-0000-0000-000000000008";
  doc.back().parent = doc[0].id; doc.back().name = "Range"; doc.back().kind = game_ui::Kind::Slider;
  doc.back().minimum = -2; doc.back().maximum = 6;
  CHECK(game_ui::Validate(doc));
  ScriptRegistry registry;
  CHECK(registry.Register<UIProbe>("UIProbe", "UIProbe"));
  TestActorState actor;
  const auto bindings = [&] {
    ScriptBinding b{&actor, std::make_unique<TestActor>(actor), {}, "Owner", {}, {}, doc[2].progressBinding->object};
    b.settings.variables = {{"Health", 28}, {"MaxHealth", 40.0}};
    b.settings.components.push_back({"UIProbe", true, {}});
    std::vector<ScriptBinding> result; result.push_back(std::move(b)); return result;
  };
  ScriptWorld world; world.ui = &doc;
  game_ui::Focus focus;
  const game_ui::Rect viewport{{0,0},{1280,720}};
  world.focusUI = [&](std::string_view id) {
    CHECK(id == doc[5].id); // Only eligible requests reach the renderer bridge.
    return focus.Select(doc, game_ui::Layout(doc, viewport), viewport, id);
  };
  world.hasUIImage = [](std::string_view key) {
    CHECK(key != "../Icon.png"); // SDK rejects invalid syntax before lookup.
    return key == "Textures/Icon.png";
  };
  ScriptRuntime rt;
  rt.Start(registry, bindings(), {}, {}, world);
  CHECK(doc[4].image == "Textures/Icon.png" && focus.Target() == doc[5].id);
  rt.UpdateUIBindings(); CHECK(doc[2].value == 28 && doc[2].maximum == 40);
  rt.Tick(0.01f); CHECK(rt.IsPaused());
  rt.DispatchUIEvents(); CHECK(UIProbe::changes.empty()); // Programmatic writes are silent.
  auto& hover = UIProbe::pointerEvents;
  const auto expectHover = [&](std::size_t index, std::string_view name, UIId id) {
    CHECK(index < hover.size() && hover[index].first == name && hover[index].second == id);
  };
  rt.SampleUIPointer(doc[4].id); rt.DispatchUIEvents(); CHECK(hover.empty()); // Non-interactive image.
  rt.SampleUIPointer(doc[6].id); rt.SampleUIPointer(doc[1].id); CHECK(hover.empty());
  rt.DispatchUIEvents(); expectHover(0, UIPointerEnter, UIProbe::button);
  rt.SampleUIPointer(doc[1].id); rt.DispatchUIEvents(); CHECK(hover.size() == 1);
  rt.SampleUIPointer(doc[5].id); rt.DispatchUIEvents();
  expectHover(1, UIPointerExit, UIProbe::button); expectHover(2, UIPointerEnter, UIProbe::checkbox);
  doc[0].visible = false; rt.DispatchUIEvents(); // An already hovered descendant can exit when hidden.
  expectHover(3, UIPointerExit, UIProbe::checkbox);
  rt.SampleUIPointer({}); doc[0].visible = true; rt.DispatchUIEvents(); CHECK(hover.size() == 4);
  rt.SampleUIPointer(doc[1].id); rt.DispatchUIEvents(); CHECK(hover.size() == 4); // Unsubscribed for hover only.
  rt.SampleUIPointer({}); rt.DispatchUIEvents(); CHECK(hover.size() == 4);
  CHECK(!rt.QueueUIActivation(doc[4].id) && !rt.QueueUIActivation(doc[6].id));
  CHECK(!rt.QueueUISliderSample(doc[5].id, 1) && !rt.QueueUISliderSample(doc[6].id, NAN));
  CHECK(rt.QueueUISliderSample(doc[6].id, 0.25f) && rt.QueueUISliderSample(doc[6].id, 0.5f));
  CHECK(doc[6].value == -2 && UIProbe::sliderChanges.empty());
  rt.DispatchUIEvents(); CHECK(doc[6].value == 2 && rt.IsPaused());
  CHECK(UIProbe::sliderChanges == std::vector<float>{2});
  CHECK(rt.QueueUISliderSample(doc[6].id, 0.5f)); rt.DispatchUIEvents();
  CHECK(UIProbe::sliderChanges.size() == 1);
  CHECK(rt.QueueUISliderSample(doc[6].id, 1)); doc[0].enabled = false;
  rt.DispatchUIEvents(); CHECK(doc[6].value == 2 && UIProbe::sliderChanges.size() == 1);
  doc[0].enabled = true;
  CHECK(rt.QueueUIActivation(doc[5].id)); doc[0].enabled = false;
  rt.DispatchUIEvents(); CHECK(!doc[5].checked && UIProbe::changes.empty());
  doc[0].enabled = true;
  CHECK(rt.QueueUIActivation(doc[5].id) && rt.QueueUIActivation(doc[5].id));
  CHECK(!doc[5].checked && UIProbe::changes.empty()); // No mutation or callback until dispatch.
  rt.DispatchUIEvents(); CHECK(!doc[5].checked && rt.IsPaused());
  CHECK((UIProbe::changes == std::vector<bool>{true, false}));
  CHECK(rt.QueueUIActivation(doc[5].id));
  rt.DispatchUIEvents(); CHECK(doc[5].checked && UIProbe::changes.size() == 2);
  CHECK(rt.QueueUIActivation(doc[5].id)); rt.DispatchUIEvents(); CHECK(!doc[5].checked);
  CHECK(rt.QueueUIActivation(doc[1].id)); doc[0].visible = false;
  rt.DispatchUIEvents(); CHECK(UIProbe::calls == 0);
  doc[0].visible = true;
  CHECK(rt.QueueUIActivation(doc[1].id)); rt.DispatchUIEvents(); CHECK(UIProbe::calls == 1);
  // A relative step runs at dispatch against the preceding pointer value, not stale callback state.
  CHECK(!rt.QueueUISliderStep(doc[5].id, true));
  CHECK(rt.QueueUISliderSample(doc[6].id, 0.875f) && rt.QueueUISliderStep(doc[6].id, true) &&
      rt.QueueUISliderStep(doc[6].id, false));
  rt.DispatchUIEvents();
  CHECK(UIProbe::sliderChanges.size() == 4 && UIProbe::sliderChanges[1] == 5 &&
      std::abs(UIProbe::sliderChanges[2] - 5.4f) < 0.001f && std::abs(doc[6].value - 5) < 0.001f);
  CHECK(rt.QueueUISliderSample(doc[6].id, 1) && rt.QueueUISliderStep(doc[6].id, true));
  rt.DispatchUIEvents(); CHECK(doc[6].value == 6 && UIProbe::sliderChanges.size() == 5);
  rt.SampleUIPointer(doc[5].id); rt.DispatchUIEvents();
  expectHover(4, UIPointerEnter, UIProbe::checkbox);
  rt.SampleUIPointer({}); // Old-scene Exit must be discarded on restart.
  UIProbe::stale = UIProbe::slider;
  CHECK(rt.QueueUISliderStep(doc[6].id, false));
  CHECK(rt.QueueUIActivation(doc[5].id));
  rt.Start(registry, bindings(), {}, {}, world);
  CHECK(UIProbe::stale != UIProbe::slider);
  rt.DispatchUIEvents(); CHECK(!doc[5].checked && UIProbe::changes.size() == 2);
  CHECK(doc[6].value == -2 && UIProbe::sliderChanges.size() == 5);
  CHECK(hover.size() == 5);
  rt.SampleUIPointer(doc[5].id); rt.DispatchUIEvents();
  expectHover(5, UIPointerEnter, UIProbe::checkbox);
  rt.Stop();
}

using GroundFace = navigation::GroundNavigation::Face;
const GroundFace LowerFace{{{0,0,0}, {0,0,2}, {2,0,0}}};
const GroundFace UpperFace{{{2,0,0}, {0,0,2}, {2,0,2}}};

void TestGroundNavigation() {
  navigation::GroundNavigation graph;
  const auto shifted = [](GroundFace face, glm::vec3 offset) {
    for (auto& p : face) p += offset;
    return face;
  };
  const GroundFace steep{{{2,0,0}, {2,0,2}, {4,4,0}}};
  const GroundFace degenerate{{{4,0,0}, {4,0,1}, {4,0,2}}};
  const GroundFace downward{{{6,0,0}, {8,0,0}, {6,0,2}}};
  const GroundFace cornerOnly{{{2,0,2}, {2,0,4}, {4,0,2}}};
  const std::array faces{LowerFace, UpperFace, shifted(LowerFace,{0,4,0}),
      shifted(LowerFace,{8,0,0}), steep, degenerate, downward, cornerOnly};
  CHECK(graph.Rebuild(faces, 20));
  const glm::vec3 from(0.25f,0.5f,0.25f), to(1.75f,-0.5f,1.75f);
  const auto path = graph.FindPath(from, to, 0.5f);
  CHECK(path.size() == 3 && path[0] == glm::vec3(from.x,0,from.z) && path[1] == glm::vec3(1,0,1) &&
      path[2] == glm::vec3(to.x,0,to.z));
  CHECK(graph.FindPath(from, to, 0.49f).empty());
  CHECK(graph.FindPath(from, from, 1).size() == 1);
  CHECK(graph.FindPath(from, {0.25f,3.8f,0.25f}, 5).empty()); // nearest floor is disconnected
  const auto upperPath = graph.FindPath({0.25f,4.2f,0.25f}, {0.75f,4.25f,0.25f}, 1);
  CHECK(upperPath.size() == 2 && upperPath.front().y == 4);
  CHECK(graph.FindPath(from, {8.25f,0,0.25f}, 1).empty());
  CHECK(graph.FindPath(from, {2.25f,0,2.25f}, 1).empty()); // touching at just one vertex
  CHECK(graph.FindPath(from, {2.5f,1,0.25f}, 1).empty()); // too steep
  CHECK(graph.FindPath(from, {4,0,1}, 1).empty()); // degenerate
  CHECK(graph.FindPath(from, {6.25f,0,0.25f}, 1).empty()); // wrong winding
  CHECK(graph.FindPath(from, {3.8f,0,1.9f}, 1).empty()); // outside all surfaces
  CHECK(graph.FindPath({NAN,0,0}, to, 1).empty() && graph.FindPath(from, to, -1).empty());
  CHECK(graph.Rebuild(faces, 80));
  CHECK(!graph.FindPath(from, {2.5f,1,0.25f}, 1).empty());
  CHECK(graph.Rebuild(std::array{LowerFace, UpperFace, UpperFace}, 0));
  CHECK(graph.FindPath(from, to, 1).empty()); // non-manifold edge is not a portal
  CHECK(!graph.Rebuild(faces, 90) && graph.FindPath(from, to, 1).empty());
  CHECK(!graph.Rebuild(std::vector<GroundFace>(graph.MaxFaces + 1, LowerFace), 45));

  std::vector<GroundFace> strip;
  for (std::size_t i = 0; i < graph.MaxVisited; ++i) {
    const glm::vec3 offset(float(i * 2),0,0);
    strip.push_back(shifted(LowerFace, offset));
    strip.push_back(shifted(UpperFace, offset));
  }
  CHECK(graph.Rebuild(strip, 0));
  CHECK(!graph.FindPath(from, {100.25f,0,0.25f}, 1).empty());
  CHECK(graph.FindPath(from, {float(graph.MaxWaypoints) * 2 + 0.25f,0,0.25f}, 1).empty());
  CHECK(graph.FindPath(from, {float(graph.MaxVisited) * 2 - 0.25f,0,0.25f}, 1).empty());
  graph.Clear();
  CHECK(graph.FindPath(from, to, 1).empty());
}

struct NavigationProbe final : ScriptBehaviour {
  static inline bool changeScene = false;
  static inline std::optional<NavigationApi> saved;
  static inline int starts = 0;
  void OnStart(ScriptContext& ctx) override {
    auto navigation = ctx.Navigation();
    if (saved) CHECK(saved->FindPath({1,0,1}, {1,0,1}).empty());
    CHECK(navigation.FindPath({NAN,0,0}, {1,0,1}).empty());
    CHECK(navigation.FindPath({1,0,1}, {1,0,1}, 101).empty());
    auto path = navigation.FindPath({1,0,1}, {1,0,1});
    CHECK(path.size() == 1 && path.front() == glm::vec3(1,0,1));
    path.front().y = 100;
    const auto cached = navigation.FindPath({1,0,1}, {1,0,1});
    CHECK(cached.size() == 1 && cached.front().y == 0);
    for (int i = 2; i < 5; ++i) {
      const glm::vec3 at(float(i),0,1);
      CHECK(!navigation.FindPath(at, at).empty());
    }
    CHECK(navigation.FindPath({5,0,1}, {5,0,1}).empty());
    saved = navigation;
    ++starts;
  }
  void OnUpdate(ScriptContext& ctx, float) override {
    CHECK(!ctx.Navigation().FindPath({1,0,1}, {1,0,1}).empty());
    CHECK(!ctx.Navigation().FindPath({5,0,1}, {5,0,1}).empty());
    CHECK(ctx.Navigation().FindPath({20,0,1}, {20,0,1}).empty());
    CHECK(ctx.Navigation().FindPath({20,0,1}, {20,0,1}).empty());
    if (changeScene) CHECK(ctx.Scene().LoadScene("Next"));
  }
  void OnDestroy(ScriptContext& ctx) override {
    CHECK(ctx.Navigation().FindPath({1,0,1}, {1,0,1}).empty());
  }
};

void TestNavigationHost() {
  ScriptRegistry registry;
  CHECK(registry.Register<NavigationProbe>("NavigationProbe", "NavigationProbe"));
  TestActorState actor;
  const auto bindings = [&] {
    std::vector<ScriptBinding> result;
    ScriptSettings config;
    config.components.push_back({"NavigationProbe", true, {}});
    result.push_back({&actor, std::make_unique<TestActor>(actor), config});
    return result;
  };
  int queries = 0;
  ScriptWorld world;
  world.findNavigationPath = [&](glm::vec3 start, glm::vec3 end, float tolerance) -> std::vector<glm::vec3> {
    CHECK(start == end && tolerance == 1);
    ++queries;
    return start.x == 20 ? std::vector<glm::vec3>{} : std::vector{start};
  };
  world.hasScene = [](auto name) { return name == "Next"; };
  world.prepareScene = [&](std::string_view) -> std::optional<PreparedScriptScene> {
    return PreparedScriptScene{bindings(), [] {}};
  };
  ScriptRuntime runtime;
  runtime.Start(registry, bindings(), {}, {}, world);
  CHECK(NavigationProbe::starts == 1 && queries == 4);
  CHECK(NavigationProbe::saved->FindPath({1,0,1}, {1,0,1}).empty());
  runtime.Tick(0.01f);
  CHECK(queries == 6);
  NavigationProbe::changeScene = true;
  runtime.Tick(0.01f);
  CHECK(queries == 6 && runtime.FlushSceneChange());
  NavigationProbe::changeScene = false;
  CHECK(NavigationProbe::starts == 2 && queries == 10);
  runtime.Start(registry, bindings(), {}, {}, world);
  CHECK(NavigationProbe::starts == 3 && queries == 14);
  runtime.Stop();
}

const std::string RefKey = "a0b1c2d3-0123-4567-89ab-cdef01234567";
class ObjectReferenceProbe final : public ScriptBehaviour {
public:
  void OnAwake(ScriptContext& ctx) override {
    const auto api = ctx.GameObject();
    const auto ref = ctx.GetProperty<GameObjectReference>("Target");
    CHECK(ref && ref->objectId == RefKey);
    CHECK(!api.Resolve({}) && !api.Resolve({"invalid"}));
    const auto target = api.Resolve(*ref);
    if (ctx.GetProperty<bool>("Ambiguous").value_or(false)) { CHECK(!target); return; }
    CHECK(target && !api.IsActive(target) && api.GetGameObjectName(target) == "renamed");
    CHECK(api.Destroy(target));
    CHECK(!api.Resolve(*ref));
    ctx.EmitAudioEvent("resolved");
  }
};

void TestObjectReferences() {
  const ScriptVariables values{{"Link", GameObjectReference{RefKey}}, {"Empty", GameObjectReference{}}};
  auto encoded = EncodeScriptVariables(values);
  CHECK(encoded["Link"]["type"].as<std::string>() == "gameobject-ref");
  CHECK(DecodeScriptVariables(YAML::Load(YAML::Dump(encoded))) == values);
  encoded["Link"]["value"] = "00000000-0000-0000-0000-000000000000";
  CHECK(DecodeScriptVariables(encoded).size() == 1);
  ScriptRegistry registry;
  CHECK(registry.Register<ObjectReferenceProbe>("ObjectReferenceProbe", "Object Reference Probe",
      {{"Target", GameObjectReference{}}, {"Ambiguous", false}}));
  ScriptRuntime runtime;
  for (const bool ambiguous : {false, true}) {
    TestActorState probe, target, duplicate;
    ScriptSettings settings;
    settings.components.push_back({"ObjectReferenceProbe", true, {{"Target", GameObjectReference{RefKey}}, {"Ambiguous", ambiguous}}});
    std::vector<ScriptBinding> bindings;
    bindings.push_back({&probe, std::make_unique<TestActor>(probe), settings});
    bindings.push_back({&target, std::make_unique<TestActor>(target), {}, "renamed", {"", 0, false}, {}, RefKey});
    if (ambiguous) bindings.push_back({&duplicate, std::make_unique<TestActor>(duplicate), {}, "duplicate", {}, {}, RefKey});
    runtime.Start(registry, std::move(bindings));
    CHECK(probe.events.size() == (ambiguous ? 0u : 1u));
    runtime.FlushCommands();
    runtime.Stop();
  }
}

class Counter final : public ScriptComponent {
public:
  void BeginPlay(ScriptContext& context) override {
    CHECK(!context.GetVariable<float>("Count"));
    CHECK(!context.GetVariable<int>("Missing"));
    CHECK(!context.SetVariable("Missing", 3));
    CHECK(!context.SetVariable("Count", 3.0f));
    CHECK(!context.SetActorRotation(glm::vec3(std::numeric_limits<float>::infinity())));
    CHECK(!context.SetProperty("Speed", std::numeric_limits<float>::quiet_NaN()));
    CHECK(!context.EmitAudioEvent(""));
    ++mCounter; // One new C++ instance per binding (including on restart).
    CHECK(context.GetVariable<int>("Count").value() == 0);
    CHECK(context.SetVariable("Count", mCounter));
    context.EmitAudioEvent("begin-counter");
  }
  void Tick(ScriptContext& context, float deltaSeconds) override {
    auto location = context.GetActorLocation();
    location.y += context.GetProperty<float>("Speed").value() * deltaSeconds;
    context.SetActorLocation(location);
    CHECK(context.SetProperty("Speed", 1.0f));
    context.EmitAudioEvent("tick-counter");
  }
  void EndPlay(ScriptContext& context) override { context.EmitAudioEvent("end-counter"); }
private:
  int mCounter = 0;
};

class Observer final : public ScriptComponent {
public:
  void BeginPlay(ScriptContext& context) override {
    CHECK(context.GetVariable<int>("Count") == 1);
    CHECK(context.GetProperty<float>("Speed") == 3.0f);
    context.EmitAudioEvent("begin-observer");
  }
  void EndPlay(ScriptContext& context) override { context.EmitAudioEvent("end-observer"); }
};

class BrokenTick final : public ScriptComponent {
public:
  void Tick(ScriptContext& context, float) override {
    context.EmitAudioEvent("broken-tick");
    throw std::runtime_error("intentional test exception");
  }
  void EndPlay(ScriptContext& context) override { context.EmitAudioEvent("broken-end"); }
};

void TestRuntime() {
  ScriptRegistry registry;
  CHECK(registry.Register<Counter>("Counter", "Counter", {{"Speed", 4.0f}}));
  CHECK(registry.Register<Observer>("EmptyDefaults", "Empty defaults", {}));
  CHECK(!registry.Register<Counter>("Counter", "Duplicate ID"));
  CHECK(!registry.Register<Counter>("Invalid", "Invalid defaults", {{"a b", 1}}));
  CHECK(registry.Register<Observer>("Observer", "Observer", {{"Speed", 3.0f}}));
  CHECK(registry.Register<BrokenTick>("Broken", "Deliberately broken"));
  const ScriptSettings config{{{"Count", 0}}, {{"Counter", true, {{"Speed", 6.0f}}},
      {"Observer", true, {{"Speed", 10}}}, {"Observer", true, {}, "OtherProject"},
      {"Observer", false, {}}, {"Missing", true, {}}, {"Broken", true, {}}}};
  TestActorState first, second;
  second.location.y = 10.0f;
  second.canMove = false;
  auto Bind = [&] {
    std::vector<ScriptBinding> bindings;
    bindings.push_back({&first, std::make_unique<TestActor>(first), config});
    bindings.push_back({&second, std::make_unique<TestActor>(second), config});
    return bindings;
  };

  ScriptRuntime runtime;
  runtime.Tick(1.0f);
  CHECK(first.events.empty());
  runtime.Start(registry, Bind());
  CHECK((first.events == std::vector<std::string>{"begin-counter", "begin-observer"}));
  CHECK(first.events == second.events);
  runtime.Tick(0.0f);
  CHECK(first.events.size() == 2);
  runtime.Tick(0.5f);
  CHECK(first.location.y == 3.0f && second.location.y == 10.0f);
  CHECK(first.events.back() == "broken-tick");
  runtime.Tick(1.0f);
  CHECK(first.location.y == 4.0f);
  CHECK(first.events.back() == "tick-counter");
  runtime.Remove(&first);
  CHECK(first.location.y == 0.0f);
  CHECK((std::vector<std::string>(first.events.end() - 3, first.events.end()) ==
      std::vector<std::string>{"broken-end", "end-observer", "end-counter"}));
  auto firstEvents = first.events;
  runtime.Remove(&first);
  runtime.Tick(1.0f);
  CHECK(first.events == firstEvents);
  // A location never accepted by the API must not be restored on stop.
  second.location.y = 12.0f;
  runtime.Stop();
  CHECK(second.location.y == 12.0f && second.events.back() == "end-counter");
  CHECK(std::get<int>(config.variables.at("Count")) == 0);
  CHECK(std::get<float>(config.components[0].overrides.at("Speed")) == 6.0f);
  runtime.Start(registry, Bind());
  runtime.Tick(1.0f);
  CHECK(first.location.y == 6.0f);
  runtime.Stop();
  CHECK(first.location.y == 0.0f);
}
class BorrowedApiProbe final : public ScriptComponent {
public:
  void BeginPlay(ScriptContext& api) override {
    saved = api.Transform();
    CHECK(saved->SetPosition({2, 0, 0}));
    CHECK(api.GetActorLocation() == glm::vec3(2, 0, 0));
    CHECK(api.Audio().Emit("modular"));
    CHECK(api.GameObject().Exists(api.Self()));
    std::jthread worker([view = *saved] { CHECK(!view.SetPosition({99, 0, 0})); });
  }
  void Tick(ScriptContext& api, float) override {
    CHECK(!saved->SetPosition({99, 0, 0}));
    CHECK(api.Transform().GetPosition() == glm::vec3(2, 0, 0));
  }
private:
  std::optional<TransformApi> saved;
};

void TestBorrowedApi() {
  TestActorState actor;
  ScriptRegistry registry;
  CHECK(registry.Register<BorrowedApiProbe>("Borrow", "Borrowed API"));
  ScriptSettings settings;
  settings.components.push_back({"Borrow", true, {}});
  std::vector<ScriptBinding> bindings;
  bindings.push_back({&actor, std::make_unique<TestActor>(actor), settings});
  ScriptRuntime runtime;
  runtime.Start(registry, std::move(bindings));
  runtime.Tick(0.1f);
  CHECK((actor.events == std::vector<std::string>{"modular"}));
  runtime.Stop();
  CHECK(actor.location == glm::vec3(0));
}

void TestDebugGeometry() {
  using Shape = detail::DebugShape;
  ScriptDebugDraw draw;
  const auto ai = 1u << static_cast<unsigned>(ScriptDebugCategory::AI);
  const auto overlay = ScriptDebugStyle{.color={2,-1,0.5f}, .duration=1, .depthTest=false, .category=ScriptDebugCategory::AI};
  CHECK(!draw.Queue({Shape::Line, {}, {}}, {}));
  CHECK(!draw.Queue({Shape::Point, {NAN,0,0}}, {}));
  CHECK(!draw.Queue({.shape=Shape::Capsule, .radius=2, .height=3}, {}));
  CHECK(!draw.Queue({Shape::Point}, {.duration=-1}));
  CHECK(!draw.Queue({Shape::Point}, {.category=static_cast<ScriptDebugCategory>(32)}));
  CHECK(draw.Queue({Shape::Arrow, {}, {0,2,0}}, overlay));
  CHECK(draw.Queue({Shape::Box, {}, {2,4,6}, {0,0,90}}, {}));
  CHECK(draw.Queue({Shape::Point}, {}));
  auto batch = draw.Sample(1, AllScriptDebugCategories);
  CHECK(batch.lines.size() == 18 && batch.depthTested == 15);
  CHECK(glm::length(batch.lines[0].start - glm::vec3(2,-1,-3)) < 0.001f);
  CHECK(batch.lines[15].color == glm::vec3(1,0,0.5f));
  CHECK(batch.lines[15].end == glm::vec3(0,2,0));
  CHECK(draw.Sample(1, 0).lines.empty()); // Filtering still consumes frame-only geometry.
  CHECK(draw.Sample(1, ai).lines.size() == 3); // Paused game clock.
  CHECK(draw.Sample(2, ai).lines.empty());
  CHECK(draw.Queue({.shape=Shape::Sphere, .radius=2}, {}));
  batch = draw.Sample(2, AllScriptDebugCategories);
  CHECK(batch.lines.size() == 48);
  for (const auto& line : batch.lines) CHECK(std::abs(glm::length(line.end) - 2) < 0.001f);
  for (unsigned i = 0; i < ScriptDebugDraw::MaxCommands; ++i)
    CHECK(draw.Queue({.shape=Shape::Capsule, .radius=1, .height=4}, {}));
  CHECK(!draw.Queue({Shape::Point}, {}));
  batch = draw.Sample(2, AllScriptDebugCategories);
  CHECK(batch.lines.size() == ScriptDebugDraw::MaxCommands * 68 && batch.lines.size() <= ScriptDebugDraw::MaxLines);
  CHECK(draw.Sample(2, AllScriptDebugCategories).lines.empty());
}

void TestDebugLabels() {
  ScriptDebugDraw draw;
  CHECK(!draw.QueueText({}, "", {}));
  CHECK(!draw.QueueText({}, "\xC0\x80", {}));
  CHECK(!draw.QueueText({}, std::string_view("a\0b", 3), {}));
  CHECK(!draw.QueueText({}, std::string(257, 'x'), {}));
  CHECK(!draw.QueueText({NAN,0,0}, "Invalid pose", {}));
  std::string text = "Gr\xC3\xBC" "n";
  CHECK(draw.QueueText({1,2,3}, text, {.color={2,-1,0.5f}, .duration=1, .category=ScriptDebugCategory::AI}));
  text.assign("Changed");
  CHECK(draw.QueueText({}, "One frame", {}));
  CHECK(draw.Sample(5, 0).labels.empty());
  auto batch = draw.Sample(5, AllScriptDebugCategories);
  CHECK(batch.lines.empty() && batch.labels.size() == 1);
  CHECK(batch.labels[0].text == "Gr\xC3\xBC" "n");
  CHECK(batch.labels[0].position == glm::vec3(1,2,3) && batch.labels[0].color == glm::vec3(1,0,0.5f));
  CHECK(draw.Sample(6, AllScriptDebugCategories).labels.empty());
  for (unsigned i = 0; i < ScriptDebugDraw::MaxCommands; ++i) CHECK(draw.QueueText({}, "Capacity", {}));
  CHECK(!draw.QueueText({}, "Overflow", {}) && !draw.Queue({detail::DebugShape::Point}, {}));
  CHECK(draw.Sample(6, AllScriptDebugCategories).labels.size() == ScriptDebugDraw::MaxCommands);
  CHECK(draw.Sample(6, AllScriptDebugCategories).labels.empty());
}

class DebugScopeProbe final : public ScriptBehaviour {
  std::optional<DebugApi> borrowed;
public:
  void OnStart(ScriptContext& ctx) override {
    if (!ctx.Scene().IsSceneLoaded("@entry")) return;
    borrowed = ctx.Debug();
    CHECK(borrowed->DrawLine({}, {1,0,0}, {1,1,1}, 10));
    CHECK(borrowed->DrawText({}, "Old scene", {1,1,1}, 10));
  }
  void OnUpdate(ScriptContext& ctx, float) override {
    CHECK(!borrowed->DrawPoint({}));
    CHECK(!borrowed->DrawText({}, "Expired wrapper"));
    CHECK(ctx.Debug().DrawRay({}, {0,0,2}));
    CHECK(ctx.Scene().LoadScene("Next"));
  }
  void OnDestroy(ScriptContext& ctx) override { CHECK(!ctx.Debug().DrawPoint({})); }
};

void TestDebugRuntime() {
  TestActorState actor;
  ScriptRegistry registry;
  CHECK(registry.Register<DebugScopeProbe>("Debug", "Debug"));
  ScriptSettings settings;
  settings.components.push_back({"Debug", true, {}});
  std::vector<ScriptBinding> bindings;
  bindings.push_back({&actor, std::make_unique<TestActor>(actor), settings});
  ScriptRuntime runtime;
  ScriptWorld world;
  world.hasScene = [](auto name) { return name == "@entry" || name == "Next"; };
  world.prepareScene = [](auto) { return std::optional(PreparedScriptScene{{}, [] {}}); };
  runtime.Start(registry, std::move(bindings), {}, {}, std::move(world));
  runtime.Tick(0.1f);
  const auto before = runtime.SampleDebugDraw(AllScriptDebugCategories);
  CHECK(before.lines.size() == 2 && before.labels.size() == 1);
  CHECK(runtime.FlushSceneChange());
  const auto after = runtime.SampleDebugDraw(AllScriptDebugCategories);
  CHECK(after.lines.empty() && after.labels.empty());
  runtime.Stop();
}

class ObjectTarget final : public ScriptComponent {
public:
  void BeginPlay(ScriptContext& api) override { api.Audio().Emit("target-start"); }
  void Tick(ScriptContext& api, float) override { api.Audio().Emit("target-tick"); }
  void EndPlay(ScriptContext& api) override { api.Audio().Emit("target-end"); }
};

class ObjectDriver final : public ScriptComponent {
  GameObjectId target, copy;
  int step = 0;
public:
  void BeginPlay(ScriptContext& ctx) override {
    auto api = ctx.GameObject();
    const auto all = api.FindGameObjects("target");
    CHECK(all.size() == 2 && api.FindGameObject("target") == all[0]);
    target = all[0];
    CHECK(api.GetGameObjectName(target) == "target");
    CHECK(api.CompareTag(target, "Enemy") && api.FindGameObjectWithTag("Enemy") == target);
    CHECK(api.FindGameObjectsWithTag("Enemy").size() == 1 && api.GetLayer(target) == 4);
    CHECK(!api.SetTag(target, "bad tag") && !api.SetLayer(target, 32));
    CHECK(api.SetTag(target, "NPC") && api.SetLayer(target, 31));
    CHECK(!ctx.Physics().Raycast({}, {0, 0, 1}, 10, 0));
    const auto hit = ctx.Physics().Raycast({}, {1, 0, 0}, 10, LayerBit(4));
    CHECK(hit && hit->object == target);
    CHECK(!api.GetLocation({target.generation + 1, target.serial}));
    CHECK(!api.SetScale(target, -2));
    CHECK(!api.GetDirectionTo(target));
    CHECK(api.SetLocation(target, {3, 0, 0}));
    CHECK(api.GetDistanceTo(target) == 3 && api.GetDirectionTo(target) == glm::vec3(1, 0, 0));
    auto t = ctx.Transform();
    CHECK(!t.LookAt(api.Self()) && t.LookAt(target));
    CHECK(glm::length(t.GetForward() - glm::vec3(1, 0, 0)) < 0.0001f);
    CHECK(t.SetScale(2));
    const glm::vec3 local{2, -3, 5};
    const auto roundtrip = t.InverseTransformPoint(t.TransformPoint(local));
    CHECK(roundtrip && glm::length(*roundtrip - local) < 0.0001f);
    CHECK(glm::length(t.InverseTransformDirection(t.TransformDirection(local)) - local) < 0.0001f);
    CHECK(t.MoveForward(2) && glm::length(t.GetPosition() - glm::vec3(2, 0, 0)) < 0.0001f);
    CHECK(t.LookAt(glm::vec3(2, 10, 0)) && t.GetForward().y > 0.99f);
    CHECK(api.HasComponent(target, "Target") && !api.IsComponentEnabled(target, "Target"));
    CHECK(api.SetComponentEnabled(target, "Target", true));
    CHECK(api.SetGameObjectName(target, "renamed") && api.GetGameObjectName(target) == "target");
    CHECK(api.SetVariable(target, "Score", 7));
    copy = api.Clone(target);
    CHECK(copy && !api.Exists(copy));
    CHECK(api.SetActive(target, false));
  }
  void Tick(ScriptContext& ctx, float) override {
    auto api = ctx.GameObject();
    if (++step == 1) {
      CHECK(api.GetGameObjectName(target) == "renamed" && api.GetGameObjectName(copy) == "renamed");
      CHECK(api.Exists(target) && !api.IsActive(target) && api.IsComponentEnabled(target, "Target"));
      CHECK(api.GetVariable<int>(copy, "Score") == 7);
      CHECK(api.CompareTag(target, "NPC") && api.CompareTag(copy, "NPC") && api.GetLayer(copy) == 31);
      CHECK(api.SetActive(target, true));
      CHECK(api.Destroy(copy, 0.25f));
    } else if (step == 2) {
      CHECK(api.IsActive(target) && api.Exists(copy));
      CHECK(api.SetComponentEnabled(target, "Target", false));
    } else if (step == 3) {
      CHECK(!api.IsComponentEnabled(target, "Target") && api.Exists(copy));
      CHECK(api.SetComponentEnabled(target, "Target", true));
    } else {
      CHECK(!api.Exists(copy));
      CHECK(!api.Destroy(copy));
    }
  }
};

void TestGameplayObjects() {
  ScriptRegistry registry;
  CHECK(registry.Register<ObjectDriver>("Driver", "Driver"));
  CHECK(registry.Register<ObjectTarget>("Target", "Target"));
  TestActorState main, first, second, clone;
  ScriptSettings driver, target;
  driver.components.push_back({"Driver", true, {}});
  target.components.push_back({"Target", false, {}});
  target.variables.emplace("Score", 0);
  std::vector<ScriptBinding> bindings;
  bindings.push_back({&main, std::make_unique<TestActor>(main), driver, "main"});
  bindings.push_back({&first, std::make_unique<TestActor>(first), target, "target", {"Enemy", 4, true}});
  bindings.push_back({&second, std::make_unique<TestActor>(second), {}, "target"});
  bool hidden = false, removed = false;
  ScriptWorld world;
  world.hide = [&](const void* item, bool value) { CHECK(item == &first); hidden = value; };
  world.layerRaycast = [&](glm::vec3, glm::vec3, float, LayerMask mask, const void* owner) -> std::optional<ScriptRayHit> {
    CHECK(owner == &main && mask == LayerBit(4));
    return ScriptRayHit{{1, 2}, {3, 0, 0}, {-1, 0, 0}, 3};
  };
  world.clone = [&](const void* item) -> std::optional<ScriptBinding> {
    CHECK(item == &first);
    clone.location = first.location;
    return ScriptBinding{&clone, std::make_unique<TestActor>(clone), target};
  };
  world.despawn = [&](const void* item) { CHECK(item == &clone); removed = true; };
  ScriptRuntime runtime;
  runtime.Start(registry, std::move(bindings), {}, {}, std::move(world));
  CHECK(first.events.empty() && runtime.FlushCommands() && hidden);
  runtime.Tick(0.125f); CHECK(first.events.empty());
  CHECK(runtime.FlushCommands() && !hidden);
  runtime.Tick(0.125f);
  CHECK((first.events == std::vector<std::string>{"target-start", "target-tick"}));
  runtime.FlushCommands(); runtime.Tick(0.0625f);
  CHECK(first.events.size() == 2);
  runtime.FlushCommands(); runtime.Tick(0.0625f);
  CHECK(runtime.FlushCommands() && removed);
  runtime.Stop();
  CHECK((first.events == std::vector<std::string>{"target-start", "target-tick", "target-tick", "target-end"}));
  CHECK(first.location == glm::vec3(0));
}

bool Near(glm::vec3 a, glm::vec3 b) { return glm::length(a - b) < 0.0001f; }

class HierarchyProbe final : public ScriptComponent {
  GameObjectId root, leaf, dynamicBody, doomed;
  unsigned tick = 0;
public:
  void BeginPlay(ScriptContext& ctx) override {
    const auto objects = ctx.GameObject();
    root = objects.FindGameObject("root");
    leaf = objects.FindGameObject("leaf");
    dynamicBody = objects.FindGameObject("dynamic");
    doomed = objects.FindGameObject("doomed");
    CHECK(!objects.SetParent(ctx.Self(), ctx.Self()));
    CHECK(!objects.SetParent(ctx.Self(), dynamicBody));
    CHECK(!objects.SetParent(dynamicBody, root));
    CHECK(!objects.SetParent(ctx.Self(), (GameObjectId{root.generation, 0})));
    CHECK(!objects.SetParent(ctx.Self(), (GameObjectId{root.generation + 1, root.serial})));
    CHECK(objects.SetParent(ctx.Self(), root));
    CHECK(objects.SetParent(leaf, ctx.Self()));
    CHECK(!objects.SetParent(root, leaf)); // queued cycle
    CHECK(objects.SetParent(doomed, root));
    CHECK(objects.Destroy(doomed)); // invalidates a queued edge before its commit
    CHECK(!objects.GetParent(ctx.Self()) && objects.GetChildren(root).empty());
  }
  void Tick(ScriptContext& ctx, float) override {
    const auto objects = ctx.GameObject();
    const auto t = ctx.Transform();
    if (++tick == 1) {
      CHECK(objects.GetParent(ctx.Self()) == root && objects.GetParent(leaf) == ctx.Self());
      CHECK(objects.GetChildren(root) == std::vector<GameObjectId>{ctx.Self()});
      CHECK(!objects.SetParent(root, leaf));
      CHECK(Near(t.GetPosition(), {10, 0, 4}) && Near(t.GetLocalPosition(), {0, 0, 2}));
      CHECK(t.GetLocalScale() == 0.5f);
      CHECK(objects.SetRotation(root, {0, 90, 0}));
      CHECK(Near(t.GetPosition(), {14, 0, 0}) && Near(t.GetForward(), {1, 0, 0}));
      CHECK(Near(*objects.GetLocation(leaf), {16, 0, 0}));
      CHECK(objects.SetLocation(root, {1, 0, 0}));
      CHECK(Near(t.GetPosition(), {5, 0, 0}) && Near(*objects.GetLocation(leaf), {7, 0, 0}));
      CHECK(t.SetLocalPosition({0, 0, 1}) && Near(t.GetPosition(), {3, 0, 0}));
      CHECK(t.SetLocalRotation({0, 90, 0}) && Near(t.GetForward(), {0, 0, -1}));
      CHECK(t.SetLocalScale(1) && t.GetScale() == 2 && objects.GetScale(leaf) == 2);
      CHECK(!objects.SetScale(root, std::numeric_limits<float>::max()));
      CHECK(objects.GetScale(root) == 2 && objects.GetScale(leaf) == 2);
      CHECK(objects.SetLocation(ctx.Self(), {7, 0, 0}) && Near(t.GetLocalPosition(), {0, 0, 3}));
      CHECK(t.SetRotation({0, 0, 0}) && Near(t.GetForward(), {0, 0, 1}));
      CHECK(t.SetScale(1) && t.GetLocalScale() == 0.5f);
    } else if (tick == 2) {
      CHECK(Near(t.GetPosition(), {8, 0, 0})); // external root motion between frames
      CHECK(objects.SetParent(leaf, {}));
      CHECK(objects.Destroy(root));
      CHECK(!objects.Exists(root) && !objects.GetParent(ctx.Self()));
    } else {
      CHECK(!objects.GetParent(ctx.Self()) && !objects.GetParent(leaf));
      CHECK(Near(t.GetPosition(), {8, 0, 0}) && Near(t.GetLocalPosition(), t.GetPosition()));
      CHECK(Near(*objects.GetLocation(leaf), {8, 0, 2}));
    }
  }
};

class AuthoredParentProbe final : public ScriptBehaviour {
public:
  void OnAwake(ScriptContext& ctx) override {
    const auto objects = ctx.GameObject();
    const auto root = objects.FindGameObject("root");
    CHECK(root && !objects.IsActive(root));
    CHECK(objects.GetParent(ctx.Self()) == root);
    CHECK(objects.GetChildren(root) == std::vector<GameObjectId>{ctx.Self()});
    CHECK(Near(ctx.Transform().GetPosition(), {10, 0, 4}) && Near(ctx.Transform().GetLocalPosition(), {0, 0, 2}));
    CHECK(objects.SetLocation(root, {11, 0, 0}));
    CHECK(Near(ctx.Transform().GetPosition(), {11, 0, 4}));
    ctx.EmitAudioEvent("validated-awake");
  }
};

void TestAuthoredParents() {
  using namespace scene_object_ids;
  const auto a = New(), b = New(), c = New(), d = New();
  std::vector<Link> graph{{a,b,true},{b,c,true},{c,{},true},{d,a,false}};
  auto links = ResolveParents(graph);
  CHECK(links[0] == 1 && links[1] == 2 && !links[2] && !links[3]);
  CHECK(CanReparent(graph, 0, c) && CanReparent(graph, 0, {}));
  CHECK(!CanReparent(graph, 0, b) && !CanReparent(graph, 0, d));
  CHECK(!CanReparent(graph, 2, a) && !CanReparent(graph, 0, a));
  CHECK(!CanReparent(graph, graph.size(), c));
  graph[2].parent = a;
  links = ResolveParents(graph);
  CHECK(!links[0] && !links[1] && !links[2]);
  graph[2].parent = "missing";
  graph[1].canLink = false;
  links = ResolveParents(graph);
  CHECK(!links[0] && !links[1] && !links[2]);
  graph = {{a,a,true},{b,a,true},{a,{},true}};
  links = ResolveParents(graph);
  CHECK(!links[0] && !links[1] && !links[2]);
  std::vector<std::string> ids;
  for (unsigned i = 0; i < MaxParentDepth + 2; ++i) ids.push_back(New());
  graph.clear();
  for (std::size_t i = 0; i < ids.size(); ++i) graph.push_back({ids[i], i ? std::string_view(ids[i-1]) : std::string_view{}, true});
  links = ResolveParents(graph);
  CHECK(links[MaxParentDepth] == MaxParentDepth - 1 && !links.back());
  graph.back().parent = {};
  CHECK(!CanReparent(graph, 0, ids.back())); // Would invalidate the deepest existing child.
  CHECK(CanReparent(graph, MaxParentDepth, ids.back()));
  ExtendedInstanceSettings row;
  row.isModelFile = "model.glb";
  row.isSceneObjectId = a;
  row.isSceneParentId = b;
  auto node = YAML::convert<ExtendedInstanceSettings>::encode(row);
  CHECK(YAML::Load(YAML::Dump(node)).as<ExtendedInstanceSettings>().isSceneParentId == b);
  node["parent-id"] = YAML::Node(YAML::NodeType::Sequence);
  CHECK(node.as<ExtendedInstanceSettings>().isSceneParentId.empty());
  YAML::Emitter writer;
  writer << YAML::BeginMap;
  YAML::EmitSceneObjectIds(writer, row);
  writer << YAML::EndMap;
  CHECK(YAML::Load(writer.c_str())["parent-id"].as<std::string>() == b);

  ScriptRegistry registry;
  CHECK(registry.Register<AuthoredParentProbe>("AuthoredParent", "Authored Parent"));
  TestActorState root{.location={10,0,0}, .scale=2}, child{.location={10,0,4}}, missing;
  ScriptSettings settings;
  settings.components.push_back({"AuthoredParent", true, {}});
  std::vector<ScriptBinding> bindings;
  bindings.push_back({&child, std::make_unique<TestActor>(child), settings, "child", {}, 2});
  bindings.push_back({nullptr, nullptr}); // Missing host must not shift parent indices.
  bindings.push_back({&root, std::make_unique<TestActor>(root), {}, "root", {"", 0, false}});
  bindings.push_back({&missing, std::make_unique<TestActor>(missing), {}, "missing", {}, 1});
  ScriptRuntime runtime;
  runtime.Start(registry, std::move(bindings));
  CHECK(child.hierarchyChild && !missing.hierarchyChild && child.events == std::vector<std::string>{"validated-awake"});
  runtime.Stop();
  CHECK(!child.hierarchyChild && Near(child.location, {10,0,4}));
}

void TestGameplayHierarchy() {
  ScriptRegistry registry;
  CHECK(registry.Register<HierarchyProbe>("HierarchyProbe", "Hierarchy Probe"));
  TestActorState root{.location={10,0,0}, .scale=2}, child{.location={10,0,4}}, leaf{.location={10,0,6}},
                 dynamicBody{.canMove=false}, doomed;
  std::vector<ScriptBinding> bindings;
  ScriptSettings script;
  script.components.push_back({"HierarchyProbe", true, {}});
  bindings.push_back({&root, std::make_unique<TestActor>(root), {}, "root"});
  bindings.push_back({&child, std::make_unique<TestActor>(child), script, "child"});
  bindings.push_back({&leaf, std::make_unique<TestActor>(leaf), {}, "leaf"});
  bindings.push_back({&dynamicBody, std::make_unique<TestActor>(dynamicBody), {}, "dynamic"});
  bindings.push_back({&doomed, std::make_unique<TestActor>(doomed), {}, "doomed"});
  ScriptRuntime rt;
  rt.Start(registry, std::move(bindings));
  rt.FlushCommands();
  CHECK(child.hierarchyChild && leaf.hierarchyChild && !doomed.hierarchyChild);
  rt.Tick(0.01f);
  root.location.x += 1;
  rt.Tick(0.01f);
  rt.FlushCommands();
  CHECK(!child.hierarchyChild && !leaf.hierarchyChild);
  rt.Tick(0.01f);
  rt.Stop();
  CHECK(Near(root.location, {10,0,0}) && Near(child.location, {10,0,4}) && Near(leaf.location, {10,0,6}));
}

void TestNavigationProfile() {
  ExtendedInstanceSettings entry;
  entry.isModelFile = "actor.glb";
  const navigation::FollowerSettings defaults, authored{4.5f, 0.3f, 8, 12, 180};
  const auto legacy = YAML::convert<ExtendedInstanceSettings>::encode(entry);
  CHECK(!legacy[YAML::ScriptNavigationKey]);
  entry.isScriptNavigation = authored;
  const auto node = YAML::convert<ExtendedInstanceSettings>::encode(entry);
  CHECK(YAML::Load(YAML::Dump(node)).as<ExtendedInstanceSettings>().isScriptNavigation == authored);
  YAML::Emitter writer;
  writer << YAML::BeginMap << YAML::Key << "model-file" << YAML::Value << entry.isModelFile;
  YAML::EmitScriptNavigation(writer, entry);
  writer << YAML::EndMap;
  CHECK(writer.good() && YAML::Load(writer.c_str()).as<ExtendedInstanceSettings>().isScriptNavigation == authored);
  const auto partial = YAML::DecodeScriptNavigation(YAML::Load("{speed: 4.5}"));
  CHECK(partial.speed == 4.5f && partial.stoppingDistance == defaults.stoppingDistance && partial.acceleration == 0 && partial.deceleration == 0 && partial.turnSpeed == 0);
  CHECK(YAML::DecodeScriptNavigation(YAML::Load("{acceleration: 1}")).acceleration == 1);
  CHECK(YAML::DecodeScriptNavigation(YAML::Load("{speed: 20, stopping-distance: 10, acceleration: 100}")).IsValid());
  for (const auto* invalid : {"null", "[2, 0.5]", "{speed: .inf}", "{speed: 0}", "{speed: 21}",
      "{speed: 5, stopping-distance: -0.1}", "{stopping-distance: 11}", "{stopping-distance: []}", "{speed: 5, acceleration: .nan}",
      "{acceleration: 0.5}", "{acceleration: 101}", "{speed: 5, deceleration: .inf}", "{deceleration: 0.5}", "{deceleration: 101}", "{turn-speed: .nan}", "{turn-speed: 721}"})
    CHECK(YAML::DecodeScriptNavigation(YAML::Load(invalid)) == defaults);
  CHECK(YAML::Load("{model-file: actor.glb}").as<ExtendedInstanceSettings>().isScriptNavigation == defaults);
}

void TestPrefabLinkHistory() {
  ExtendedInstanceSettings before;
  before.isModelFile = "actor.glb";
  CHECK(!YAML::convert<ExtendedInstanceSettings>::encode(before)[YAML::PrefabLinkKey].IsDefined());
  CHECK(!YAML::Load("{model-file: actor.glb}").as<ExtendedInstanceSettings>().isPrefabLink);
  for (const auto* invalid : {"null", "[]", "{project: demo, bad: Target.prefab}",
      "{project: ../demo, reference: Target.prefab}", "{project: demo, reference: ../Target.prefab}",
      "{project: demo, reference: ''}", "{project: demo, reference: Target.glb}"})
    CHECK(!YAML::DecodePrefabLink(YAML::Load(invalid)));
  const PrefabInstanceLink link{"Other Project", "Props/Target.prefab"};
  before.isPrefabLink = link;
  const auto node = YAML::convert<ExtendedInstanceSettings>::encode(before);
  CHECK(YAML::Load(YAML::Dump(node)).as<ExtendedInstanceSettings>().isPrefabLink == link);
  YAML::Emitter writer;
  writer << YAML::BeginMap << YAML::Key << "model-file" << YAML::Value << before.isModelFile;
  YAML::EmitPrefabLink(writer, before);
  writer << YAML::EndMap;
  CHECK(writer.good() && YAML::Load(writer.c_str()).as<ExtendedInstanceSettings>().isPrefabLink == link);

  auto instance = std::make_shared<AssimpInstance>(std::make_shared<AssimpModel>());
  const auto identity = scene_object_ids::New();
  CHECK(instance->initializeSceneObjectId(identity));
  before.isSceneObjectId = identity;
  before.isSceneParentId = scene_object_ids::New();
  before.isWorldPosition = {1, 2, 3}; before.isScale = 2;
  before.isObjectName = "Placed target";
  before.isGameplay.layer = 31;
  before.isScripting.variables.emplace("Health", 5);
  instance->setInstanceSettings(before);
  AssimpSettingsContainer history(nullptr);
  history.getInstanceEditModeCallbackFunction = [] { return instanceEditMode::move; };
  history.setInstanceEditModeCallbackFunction = [](instanceEditMode) {};
  history.getSelectedInstanceCallbackFunction = [] { return 1; };
  history.setSelectedInstanceCallbackFunction = [](int) {};
  InstanceSettings source;
  source.isGameplay.layer = 12;
  source.isScripting.variables.emplace("Health", 20);
  source.isAudioSources["Cue"].volume = 0.3f;
  source.isFirstAnimClipNr = 3;
  const auto reverted = prefab::RevertedInstance(before, source);
  CHECK(reverted.isPrefabLink == link && reverted.isSceneObjectId == identity && reverted.isSceneParentId == before.isSceneParentId);
  CHECK(reverted.isObjectName == before.isObjectName && reverted.isModelFile == before.isModelFile);
  CHECK(reverted.isWorldPosition == before.isWorldPosition && reverted.isScale == before.isScale);
  CHECK(reverted.isGameplay.layer == 12 && std::get<int>(reverted.isScripting.variables.at("Health")) == 20);
  CHECK(reverted.isAudioSources.at("Cue").volume == 0.3f && reverted.isFirstAnimClipNr == 3);
  history.applyEditInstanceSettings(instance, reverted, before);
  instance->setInstanceSettings(reverted);
  auto unpacked = reverted;
  unpacked.isPrefabLink.reset();
  history.applyEditInstanceSettings(instance, unpacked, reverted);
  instance->setInstanceSettings(unpacked);
  CHECK(!instance->getInstanceSettings().isPrefabLink);
  history.undo(); CHECK(instance->getInstanceSettings().isPrefabLink == link);
  history.undo(); CHECK(instance->getSceneObjectId() == identity && instance->getInstanceSettings().isGameplay.layer == 31);
  history.redo(); CHECK(instance->getInstanceSettings().isGameplay.layer == 12);
  history.redo(); CHECK(!instance->getInstanceSettings().isPrefabLink && instance->getWorldPosition() == before.isWorldPosition);
}

void TestPrefabViewportPlacement() {
  const glm::vec2 origin{80, 120}, size{800, 600};
  const glm::vec3 expected{2, 0, -3};
  const auto view = glm::lookAtRH(glm::vec3{0, 6, 8}, glm::vec3{0}, glm::vec3{0, 1, 0});
  for (auto projection : {glm::perspectiveRH_ZO(glm::radians(65.0f), size.x / size.y, 0.1f, 500.0f),
                          glm::orthoRH_ZO(-8.0f, 8.0f, -6.0f, 6.0f, -100.0f, 100.0f)}) {
    projection[1][1] *= -1;
    const auto matrix = projection * view;
    const auto clip = matrix * glm::vec4(expected, 1);
    const auto pixel = origin + (glm::vec2(clip) / clip.w + 1.0f) * 0.5f * size;
    const auto point = prefab::ViewportPlacement(matrix, pixel, origin, size);
    CHECK(point && point->y == 0 && glm::length(*point - expected) < 0.005f);
    CHECK(!prefab::ViewportPlacement(matrix, origin + size, origin, size));
    CHECK(!prefab::ViewportPlacement(matrix, pixel, origin, {0, 600}));
    CHECK(!prefab::ViewportPlacement(matrix, {NAN, pixel.y}, origin, size));
  }
  auto projection = glm::perspectiveRH_ZO(glm::radians(65.0f), size.x / size.y, .1f, 500.0f);
  projection[1][1] *= -1;
  const glm::vec2 center = origin + size * .5f;
  const auto at = [](glm::vec3 eye, glm::vec3 target) { return glm::lookAtRH(eye, target, {0, 1, 0}); };
  CHECK(!prefab::ViewportPlacement(glm::mat4{0}, center, origin, size));
  CHECK(!prefab::ViewportPlacement(projection * at({0, 5, 0}, {0, 5, -1}), center, origin, size));
  CHECK(!prefab::ViewportPlacement(projection * at({0, 5, 0}, {0, 6, -1}), center, origin, size));
  CHECK(!prefab::ViewportPlacement(projection * at({0, 600, 0}, {0, 599, -1}), center, origin, size));
}

void TestPrefabTree(const std::filesystem::path& project) {
  namespace fs = std::filesystem;
  fs::create_directories(project / "Assets/Models");
  std::ofstream(project / "Assets/Models/actor.glb") << "actor";
  prefab::Asset root{"Root", {}}, child{"Child", {}}, leaf{"Leaf", {}};
  root.settings.isModelFile = child.settings.isModelFile = leaf.settings.isModelFile = "Models/actor.glb";
  child.settings.isWorldPosition = {2, 0, 0};
  leaf.settings.isWorldPosition = {0, 1, 0};
  leaf.settings.isScripting.variables["Value"] = 23;
  const prefab::Tree tree{{root, {}}, {child, 0}, {leaf, 1}};
  CHECK(prefab::CreateTree(project, "Tree.prefab", tree));
  CHECK(!prefab::CreateTree(project, "Tree.prefab", tree));
  CHECK(!prefab::Read(project, "Tree.prefab"));
  CHECK(!prefab::ApplySettings(project, "Tree.prefab", root.settings));
  const auto saved = prefab::ReadTree(project, "Tree.prefab");
  CHECK(saved && saved->size() == 3 && saved->at(2).parent == 1);
  const auto pose = ScriptObjectTransform{{10, 0, 0}, {0, 0, 90}, 2};
  const auto prepared = prefab::PrepareTree(*saved, pose);
  const auto second = prefab::PrepareTree(*saved, pose);
  CHECK(prepared && second && prepared->size() == 3);
  CHECK(prepared->at(0).isSceneParentId.empty());
  CHECK(prepared->at(1).isSceneParentId == prepared->at(0).isSceneObjectId);
  CHECK(prepared->at(2).isSceneParentId == prepared->at(1).isSceneObjectId);
  CHECK(prepared->at(2).isSceneObjectId != second->at(2).isSceneObjectId);
  CHECK(Near(prepared->at(1).isWorldPosition, {10, 4, 0}));
  CHECK(Near(prepared->at(2).isWorldPosition, {8, 4, 0}));
  CHECK(prepared->at(2).isObjectName == "Leaf" && prepared->at(2).isScale == 2);
  CHECK(std::get<int>(prepared->at(2).isScripting.variables.at("Value")) == 23);

  // Staging uses exact loaded asset keys and can prepare a mixed-model group without touching a scene.
  const auto modelA = std::make_shared<AssimpModel>();
  const auto modelB = MakeHeadlessAnimatedModel(false);
  modelA->getModelSettings().msModelFilename = "actor.glb";
  modelA->getModelSettings().msModelFilenamePath = "Models/actor.glb";
  modelB->getModelSettings().msModelFilename = "prop.glb";
  modelB->getModelSettings().msModelFilenamePath = "Models/prop.glb";
  std::ofstream(project / "Assets/Models/prop.glb") << "prop";
  fs::create_directories(project / "Assets/Audio");
  std::ofstream(project / "Assets/Audio/Cue.ogg") << "cue";
  auto mixed = tree;
  mixed[1].asset.settings.isModelFile = "Models/prop.glb";
  mixed[1].asset.settings.isAudioSources["Cue"].file = "Audio/Cue.ogg";
  mixed[0].asset.settings.isWorldRotation = {0, 0, 90};
  mixed[0].asset.settings.isScale = 2;
  const prefab::ResidentModels resident{{"Models/actor.glb", modelA}, {"Models/prop.glb", modelB}};
  const prefab::ResidentModels caseVariant{{"Models/ACTOR.glb", modelA}, {"Models/PROP.glb", modelB}};
  CHECK(prefab::FindResidentModel(project, caseVariant, "Models/actor.glb") == modelA);
  CHECK(prefab::StageEditorTree(project, mixed, caseVariant));
  CHECK(!prefab::FindResidentModel(project, caseVariant, "Other/actor.glb"));
  const prefab::ResidentModels ambiguousCase{{"Models/ACTOR.glb", modelA}, {"models/Actor.glb", modelB}};
  CHECK(!prefab::FindResidentModel(project, ambiguousCase, "Models/actor.glb"));
  std::string dropError;
  CHECK(!prefab::StageEditorTree(project, mixed, {{"Models/actor.glb", modelA}}, {}, &dropError));
  CHECK(dropError.find("Models/prop.glb") != std::string::npos);
  mixed[1].asset.settings.isFirstAnimClipNr = 999;
  CHECK(!prefab::StageEditorTree(project, mixed, resident));
  mixed[1].asset.settings.isFirstAnimClipNr = 0;
  modelB->getModelSettings().isPhysX.type = PhysicsBodyType::dynamicBody;
  CHECK(!prefab::StageEditorTree(project, mixed, resident));
  modelB->getModelSettings().isPhysX.type = PhysicsBodyType::kinematicBody;
  mixed[1].asset.settings.isAudioSources["Cue"].file = "Audio/Absent.ogg";
  CHECK(!prefab::StageEditorTree(project, mixed, resident));
  mixed[1].asset.settings.isAudioSources["Cue"].file = "Audio/Cue.ogg";
  auto staged = prefab::StageEditorTree(project, mixed, resident, pose.position);
  CHECK(staged && staged->size() == 3);
  auto& group = *staged;
  CHECK(group[0]->getModel() == modelA && group[1]->getModel() == modelB && group[2]->getModel() == modelA);
  CHECK(Near(group[2]->getWorldPosition(), {8, 4, 0}));
  CHECK(group[1]->getSceneParentId() == group[0]->getSceneObjectId());
  CHECK(group[2]->getSceneParentId() == group[1]->getSceneObjectId());
  CHECK(!group[0]->getPrefabLink() && !group[2]->getPrefabLink());
  CHECK(fs::is_regular_file(fs::u8path(group[1]->getInstanceSettings().isAudioSources.at("Cue").file)));

  // Capture an authored branch from a flat, out-of-order scene list. Its external parent and sibling are excluded.
  const auto outside = std::make_shared<AssimpInstance>(modelA);
  CHECK(outside->initializeSceneObjectId(scene_object_ids::New()));
  const auto setParent = [](const auto& member, const auto& parent) {
    auto settings = member->getInstanceSettings();
    settings.isSceneParentId = parent ? parent->getSceneObjectId() : std::string{};
    member->setInstanceSettings(std::move(settings));
  };
  setParent(group[0], outside);
  const std::vector<std::shared_ptr<AssimpInstance>> authored{nullptr, group[2], outside, group[1], group[0]};
  const auto resolve = [&](AssimpInstance& item) -> std::optional<prefab::Asset> {
    auto object = item.getInstanceSettings();
    object.isModelFile = item.getModel()->getModelFileNamePath();
    if (item.getModel() == modelB) object.isAudioSources.at("Cue").file = "Audio/Cue.ogg";
    return prefab::Asset{object.isObjectName, std::move(object)};
  };
  const auto exported = prefab::CaptureEditorTree(authored, *group[0], [&](AssimpInstance& item) {
    auto asset = resolve(item);
    if (&item == group[0].get())
      asset->settings.isScripting.variables["Target"] = GameObjectReference{group[2]->getSceneObjectId()};
    if (&item == group[2].get())
      asset->settings.isScripting.components.push_back({"Test", true, {{"Anchor", GameObjectReference{group[0]->getSceneObjectId()}}}});
    return asset;
  });
  CHECK(exported && exported->size() == 3 && !exported->front().parent && exported->at(2).parent == 1);
  CHECK(exported->at(0).asset.settings.isSceneParentId.empty() && exported->at(1).asset.settings.isSceneObjectId.empty());
  CHECK(Near(exported->at(0).asset.settings.isWorldPosition, {10, 0, 0}));
  CHECK(Near(exported->at(1).asset.settings.isWorldPosition, {2, 0, 0}));
  CHECK(Near(exported->at(2).asset.settings.isWorldPosition, {0, 1, 0}));
  CHECK(std::get<int>(exported->at(2).asset.settings.isScripting.variables.at("Value")) == 23);
  CHECK(prefab::CreateTree(project, "Exported.prefab", *exported));
  const auto reopened = prefab::ReadTree(project, "Exported.prefab");
  CHECK(reopened);
  CHECK(reopened->at(0).objectLinks.size() == 1 && reopened->at(0).objectLinks[0].target == 2);
  CHECK(reopened->at(2).objectLinks.size() == 1 && reopened->at(2).objectLinks[0].slot == 0);
  const auto placed = prefab::StageEditorTree(project, *reopened, resident);
  const auto another = prefab::StageEditorTree(project, *reopened, resident);
  CHECK(placed && another);
  const auto target = [](const auto& branch) {
    return std::get<GameObjectReference>(branch[0]->getScriptSettings().variables.at("Target")).objectId;
  };
  CHECK(target(*placed) == (*placed)[2]->getSceneObjectId());
  CHECK(target(*another) == (*another)[2]->getSceneObjectId() && target(*placed) != target(*another));
  CHECK(std::get<GameObjectReference>((*placed)[2]->getScriptSettings().components[0].overrides.at("Anchor")).objectId == (*placed)[0]->getSceneObjectId());
  // Link two independent placements and revert one in scene order, not template order.
  for (const auto* branch : {&*placed, &*another}) {
    const auto key = branch->front()->getSceneObjectId();
    for (std::size_t i = 0; i < branch->size(); ++i) {
      auto settings = (*branch)[i]->getInstanceSettings();
      settings.isPrefabLink = PrefabInstanceLink{"demo", "Exported.prefab", key, i, (*reopened)[i].asset.name};
      CHECK(settings.isPrefabLink->IsValid());
      CHECK(YAML::DecodePrefabLink(YAML::Load(YAML::Dump(YAML::EncodePrefabLink(settings)))) == settings.isPrefabLink);
      (*branch)[i]->setInstanceSettings(settings);
    }
  }
  const auto groupLink = *placed->front()->getPrefabLink();
  auto changed = placed->front()->getInstanceSettings();
  changed.isGameplay.layer = 17;
  changed.isObjectName = "Placed Root";
  changed.isSceneParentId = outside->getSceneObjectId();
  changed.isWorldPosition = {25, 0, 0};
  changed.isScripting.variables.erase("Target");
  placed->front()->setInstanceSettings(changed);
  const std::vector<std::shared_ptr<AssimpInstance>> linkedScene{(*placed)[2], (*another)[0], (*placed)[0], (*placed)[1]};
  const auto members = prefab::LinkedEditorMembers(linkedScene, groupLink);
  CHECK(members.size() == 3 && members[1] == placed->front());
  const auto source = prefab::StageEditorTree(project, *reopened, resident);
  CHECK(source);
  const auto reverted = prefab::RevertEditorTree(members, *source, groupLink);
  CHECK(reverted && reverted->at(1).isGameplay.layer == 0);
  CHECK(reverted->at(1).isObjectName == "Placed Root" && reverted->at(1).isSceneParentId == changed.isSceneParentId);
  CHECK(reverted->at(1).isWorldPosition == changed.isWorldPosition && reverted->at(1).isPrefabLink == groupLink);
  CHECK(std::get<GameObjectReference>(reverted->at(1).isScripting.variables.at("Target")).objectId == (*placed)[2]->getSceneObjectId());
  CHECK(!prefab::RevertEditorTree(std::span(members).first(2), *source, groupLink));
  auto detached = members[0]->getInstanceSettings();
  const auto original = detached;
  detached.isSceneParentId.clear();
  members[0]->setInstanceSettings(detached);
  CHECK(!prefab::RevertEditorTree(members, *source, groupLink));
  auto fullScene = linkedScene;
  fullScene.push_back(outside);
  CHECK(!prefab::RestoreEditorTreeParents(linkedScene, members, *source, groupLink)); // Missing external parent.
  CHECK(!prefab::RestoreEditorTreeParents(fullScene, std::span(members).first(2), *source, groupLink));
  const auto restored = prefab::RestoreEditorTreeParents(fullScene, members, *source, groupLink);
  CHECK(restored && restored->at(0).isSceneParentId == original.isSceneParentId);
  CHECK(restored->at(0).isWorldPosition == detached.isWorldPosition && YAML::Dump(EncodeScriptSettings(restored->at(0).isScripting)) == YAML::Dump(EncodeScriptSettings(detached.isScripting)));
  CHECK(restored->at(1).isSceneParentId == outside->getSceneObjectId());
  setParent(outside, members[0]); // Currently valid, but the proposed restoration would form a cycle.
  CHECK(!prefab::RestoreEditorTreeParents(fullScene, members, *source, groupLink));
  setParent(outside, std::shared_ptr<AssimpInstance>{});
  const auto extra = std::make_shared<AssimpInstance>(modelA);
  CHECK(extra->initializeSceneObjectId(members[0]->getSceneObjectId()));
  auto duplicateScene = fullScene;
  duplicateScene.push_back(extra);
  CHECK(!prefab::RestoreEditorTreeParents(duplicateScene, members, *source, groupLink));
  // Restoring an internal edge must not break an existing external descendant's depth limit.
  auto deepScene = fullScene;
  auto previous = members[0];
  for (unsigned i = 0; i < scene_object_ids::MaxParentDepth; ++i) {
    auto child = std::make_shared<AssimpInstance>(modelA);
    CHECK(child->initializeSceneObjectId(scene_object_ids::New()));
    setParent(child, previous);
    previous = child;
    deepScene.push_back(std::move(child));
  }
  CHECK(!prefab::RestoreEditorTreeParents(deepScene, members, *source, groupLink));
  CHECK(members[0]->getSceneParentId().empty());
  AssimpSettingsContainer parentHistory(nullptr);
  parentHistory.getInstanceEditModeCallbackFunction = [] { return instanceEditMode::move; };
  parentHistory.getSelectedInstanceCallbackFunction = [] { return 1; };
  parentHistory.applyInstanceGroup({{members[0], detached, restored->at(0)}});
  members[0]->setInstanceSettings(restored->at(0));
  parentHistory.undo();
  CHECK(members[0]->getSceneParentId().empty());
  parentHistory.redo();
  CHECK(members[0]->getSceneParentId() == original.isSceneParentId);
  members[0]->setInstanceSettings(original);
  AssimpSettingsContainer linkedHistory(nullptr);
  linkedHistory.getInstanceEditModeCallbackFunction = [] { return instanceEditMode::move; };
  linkedHistory.getSelectedInstanceCallbackFunction = [] { return 1; };
  std::vector<AuthoredInstanceEdit> unpack;
  for (const auto& member : members) {
    auto old = member->getInstanceSettings();
    auto next = old;
    next.isPrefabLink.reset();
    unpack.push_back({member, std::move(old), std::move(next)});
  }
  linkedHistory.applyInstanceGroup(unpack);
  for (const auto& entry : unpack) entry.instance.lock()->setInstanceSettings(entry.after);
  CHECK(prefab::LinkedEditorMembers(linkedScene, groupLink).empty());
  linkedHistory.undo();
  CHECK(prefab::LinkedEditorMembers(linkedScene, groupLink).size() == 3);
  linkedHistory.redo();
  CHECK(prefab::LinkedEditorMembers(linkedScene, groupLink).empty() && another->front()->getPrefabLink());
  // Apply reads one source snapshot and overwrites only supported fields for the whole group.
  linkedHistory.undo(); // Restore all source links before applying.
  const auto applyPath = project / "Assets/Prefabs/Exported.prefab";
  const auto readRaw = [&] {
    std::ifstream input(applyPath, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(input), {});
  };
  auto extraYaml = YAML::Load(readRaw());
  extraYaml["nodes"][1]["object"]["future-field"] = "keep";
  extraYaml["nodes"][1]["object"]["anim-clip-number"] = 0;
  auto clipEdit = (*placed)[1]->getInstanceSettings();
  clipEdit.isSecondAnimClipNr = 1;
  (*placed)[1]->setInstanceSettings(clipEdit);
  std::ofstream(applyPath) << YAML::Dump(extraYaml);
  const auto rawBefore = readRaw();
  auto applySettings = placed->front()->getInstanceSettings();
  applySettings.isScripting.variables["Target"] = GameObjectReference{outside->getSceneObjectId()};
  placed->front()->setInstanceSettings(applySettings);
  CHECK(!prefab::ApplyEditorTree(project, groupLink, members, resident, resolve));
  CHECK(readRaw() == rawBefore);
  applySettings.isScripting.variables["Target"] = GameObjectReference{(*placed)[1]->getSceneObjectId()};
  placed->front()->setInstanceSettings(applySettings);
  CHECK(!prefab::ApplyEditorTree(project, groupLink, std::span(members).first(2), resident, resolve));
  CHECK(readRaw() == rawBefore);
  HANDLE lockedTree = CreateFileW(applyPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  CHECK(lockedTree != INVALID_HANDLE_VALUE);
  CHECK(!prefab::ApplyEditorTree(project, groupLink, members, resident, resolve));
  CloseHandle(lockedTree);
  CHECK(readRaw() == rawBefore);
  CHECK(prefab::ApplyEditorTree(project, groupLink, members, resident, resolve));
  const auto applied = prefab::ReadTree(project, "Exported.prefab");
  CHECK(applied && applied->at(0).asset.name == reopened->at(0).asset.name);
  CHECK(applied->at(0).asset.settings.isWorldPosition == reopened->at(0).asset.settings.isWorldPosition);
  CHECK(applied->at(0).asset.settings.isGameplay.layer == 17 && applied->at(0).objectLinks.at(0).target == 1);
  CHECK(applied->at(1).asset.settings.isSecondAnimClipNr == 1);
  CHECK(applied->at(2).parent == reopened->at(2).parent && applied->at(2).objectLinks.at(0).target == 0);
  CHECK(YAML::Load(readRaw())["nodes"][1]["object"]["future-field"].as<std::string>() == "keep");
  CHECK(placed->front()->getWorldPosition() == applySettings.isWorldPosition && another->front()->getInstanceSettings().isGameplay.layer == 0);
  auto brokenLinks = *reopened;
  brokenLinks[0].objectLinks.push_back(brokenLinks[0].objectLinks[0]);
  CHECK(!prefab::PrepareTree(brokenLinks));
  brokenLinks[0].objectLinks.pop_back();
  brokenLinks[0].objectLinks[0].target = 3;
  CHECK(!prefab::PrepareTree(brokenLinks));
  brokenLinks[0].objectLinks[0].target = 2;
  brokenLinks[0].objectLinks[0].slot = 99;
  CHECK(!prefab::PrepareTree(brokenLinks));
  CHECK(placed && (*placed)[0]->getSceneObjectId() != group[0]->getSceneObjectId());
  CHECK(Near((*placed)[2]->getWorldPosition(), group[2]->getWorldPosition()));
  CHECK(group[0]->getSceneParentId() == outside->getSceneObjectId());
  CHECK(!prefab::CaptureEditorTree(group, *outside, resolve));
  CHECK(!prefab::CaptureEditorTree(authored, *group[0], [&](AssimpInstance& item) -> std::optional<prefab::Asset> {
    return &item == group[2].get() ? std::nullopt : resolve(item);
  }));
  auto ambiguous = authored;
  const auto duplicate = std::make_shared<AssimpInstance>(modelA);
  CHECK(duplicate->initializeSceneObjectId(group[1]->getSceneObjectId()));
  ambiguous.push_back(duplicate);
  CHECK(!prefab::CaptureEditorTree(ambiguous, *group[0], resolve));
  setParent(group[0], group[2]);
  CHECK(!prefab::CaptureEditorTree(authored, *group[0], resolve));
  setParent(group[0], std::shared_ptr<AssimpInstance>{});
  modelB->getModelSettings().isPhysX.type = PhysicsBodyType::dynamicBody;
  CHECK(!prefab::CaptureEditorTree(authored, *group[0], resolve));
  modelB->getModelSettings().isPhysX.type = PhysicsBodyType::kinematicBody;
  CHECK(!prefab::CaptureEditorTree(authored, *group[0], [&](AssimpInstance& item) -> std::optional<prefab::Asset> {
    auto asset = resolve(item);
    if (&item == group[2].get()) asset->settings.isScripting.variables["Reference"] = GameObjectReference{outside->getSceneObjectId()};
    return asset;
  }));
  auto oversized = authored;
  while (oversized.size() < prefab::MaxTreeNodes + 4) {
    auto extra = std::make_shared<AssimpInstance>(modelA);
    CHECK(extra->initializeSceneObjectId(scene_object_ids::New()));
    setParent(extra, group[0]);
    oversized.push_back(std::move(extra));
  }
  CHECK(!prefab::CaptureEditorTree(oversized, *group[0], resolve));

  // Use real history with the same parent-first insertion and grouped deletion order as the editor.
  AssimpSettingsContainer history(nullptr);
  history.getInstanceEditModeCallbackFunction = [] { return instanceEditMode::move; };
  history.setInstanceEditModeCallbackFunction = [](instanceEditMode) {};
  int selected = 1;
  history.setSelectedInstanceCallbackFunction = [&](int index) { selected = index; };
  std::vector<std::shared_ptr<AssimpInstance>> published = group;
  group[0]->setInstanceIndexPosition(0);
  group[1]->setInstanceIndexPosition(1);
  group[2]->setInstanceIndexPosition(2);
  group[2]->setInstancePerModelIndexPosition(1);
  history.instanceDeleteCallbackFunction = [&](auto item, bool record) {
    CHECK(!record && published.back() == item);
    published.pop_back();
  };
  history.instanceAddExistingCallbackFunction = [&](auto item, int index, int) {
    CHECK(index == published.size());
    published.push_back(std::move(item));
  };
  history.applyNewMultiInstance(group, 1, 0);
  CHECK(history.getUndoSize() == 1);
  history.undo();
  CHECK(published.empty() && selected == 0 && history.getRedoSize() == 1);
  // The missing model belongs to the middle member, not the last member.
  history.instanceGetModelCallbackFunction = [&](const std::string& path) -> std::shared_ptr<AssimpModel> {
    return path == modelA->getModelFileNamePath() ? modelA : nullptr;
  };
  history.redo();
  CHECK(published.empty() && selected == 0 && history.getRedoSize() == 1);
  history.instanceGetModelCallbackFunction = [&](const std::string& path) -> std::shared_ptr<AssimpModel> {
    return path == modelA->getModelFileNamePath() ? modelA : modelB;
  };
  history.redo();
  CHECK(published == group && selected == 1 && history.getUndoSize() == 1);
  CHECK(published[2]->getSceneParentId() == published[1]->getSceneObjectId());

  auto invalid = tree;
  invalid[1].parent = 2;
  CHECK(!prefab::PrepareTree(invalid) && !prefab::CreateTree(project, "Cycle.prefab", invalid));
  invalid = tree;
  invalid[1].parent.reset();
  CHECK(!prefab::PrepareTree(invalid));
  invalid = tree;
  invalid[1].asset.settings.isWorldPosition.x = (std::numeric_limits<float>::max)();
  CHECK(!prefab::PrepareTree(invalid, pose));
  invalid = tree;
  invalid[2].asset.settings.isScripting.variables["Ref"] = GameObjectReference{scene_object_ids::New()};
  CHECK(!prefab::CreateTree(project, "SceneRef.prefab", invalid));
  invalid = tree;
  invalid[2].asset.settings.isModelFile = "Models/missing.glb";
  CHECK(!prefab::CreateTree(project, "Missing.prefab", invalid));
  invalid = tree;
  invalid[2].asset.settings.isAudioSources["Cue"].file = "Audio/Missing.ogg";
  CHECK(!prefab::CreateTree(project, "MissingAudio.prefab", invalid));
  invalid = tree;
  while (invalid.size() <= scene_object_ids::MaxParentDepth + 1)
    invalid.push_back({leaf, invalid.size() - 1});
  CHECK(!prefab::PrepareTree(invalid));
  const auto path = project / "Assets/Prefabs/Tree.prefab";
  std::ifstream input(path);
  auto yaml = YAML::Load(input);
  input.close();
  yaml["nodes"][2]["parent"] = 3;
  std::ofstream(path) << YAML::Dump(yaml);
  CHECK(!prefab::ReadTree(project, "Tree.prefab"));
  yaml["nodes"][2]["parent"] = 1;
  yaml["nodes"][2]["object"]["model-file"] = "Models/missing.glb";
  std::ofstream(path) << YAML::Dump(yaml);
  CHECK(!prefab::ReadTree(project, "Tree.prefab"));
}

void TestApplyPrefabSettings(const std::filesystem::path& project) {
  namespace fs = std::filesystem;
  fs::create_directories(project / "Assets/Models");
  std::ofstream(project / "Assets/Models/actor.glb") << "actor";
  std::ofstream(project / "Assets/Models/other.glb") << "other";
  prefab::Asset asset;
  asset.name = "Source";
  asset.settings.isModelFile = "Models/actor.glb";
  asset.settings.isWorldPosition = {1, 2, 3};
  asset.settings.isScripting.variables["Old"] = 1;
  CHECK(prefab::Create(project, "Source.prefab", asset));
  const auto file = project / "Assets/Prefabs/Source.prefab";
  const auto read = [&] {
    std::ifstream in(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
  };
  auto yaml = YAML::Load(read());
  yaml["future"] = true;
  yaml["object"]["future-setting"] = 7;
  std::ofstream(file, std::ios::binary) << YAML::Dump(yaml);
  const auto before = read();
  const auto otherInstance = prefab::Read(project, "Source.prefab");
  CHECK(otherInstance);
  auto edited = asset.settings;
  edited.isObjectName = "Placed";
  edited.isWorldPosition = {9, 8, 7};
  edited.isScale = 2;
  edited.isScripting.variables.clear();
  edited.isGameplay.layer = 31;
  edited.isModelFile = "Models/other.glb";
  CHECK(!prefab::ApplySettings(project, "Source.prefab", edited) && read() == before);
  edited.isModelFile = asset.settings.isModelFile;
  edited.isAudioSources["Cue"].file = "Audio/Missing.ogg";
  CHECK(!prefab::ApplySettings(project, "Source.prefab", edited) && read() == before);
  edited.isAudioSources.clear();
  CHECK(!prefab::ApplySettings(project, "../Source.prefab", edited));
  CHECK(!prefab::ApplySettings(project, "Missing.prefab", edited));
  HANDLE lock = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  CHECK(lock != INVALID_HANDLE_VALUE);
  CHECK(!prefab::ApplySettings(project, "Source.prefab", edited));
  CloseHandle(lock);
  CHECK(read() == before);
  CHECK(prefab::ApplySettings(project, "Source.prefab", edited));
  const auto saved = prefab::Read(project, "Source.prefab");
  CHECK(saved && saved->name == "Source" && saved->settings.isWorldPosition == glm::vec3(1,2,3));
  CHECK(saved->settings.isScale == 1 && saved->settings.isGameplay.layer == 31 && saved->settings.isScripting.empty());
  CHECK(otherInstance->settings.isGameplay.layer == 0 && otherInstance->settings.isScripting.variables.contains("Old"));
  const auto updated = YAML::Load(read());
  CHECK(updated["future"].as<bool>() && updated["object"]["future-setting"].as<int>() == 7);
}

void TestPrefabAssets(const std::filesystem::path& project) {
  namespace fs = std::filesystem;
  fs::create_directories(project / "Assets/Models");
  std::ofstream(project / "Assets/Models/actor.glb") << "test reference";
  prefab::Asset asset;
  asset.name = "Chest";
  asset.settings.isPrefabLink = PrefabInstanceLink{"demo", "Target.prefab"};
  asset.settings.isModelFile = "Models/actor.glb";
  asset.settings.isSceneObjectId = scene_object_ids::New();
  asset.settings.isSceneParentId = scene_object_ids::New();
  asset.settings.isGameplay = {"Collectible", 5, false};
  asset.settings.isWorldPosition = {3, 5, 7};
  asset.settings.isWorldRotation = {1, 2, 3};
  asset.settings.isScale = 1.5f;
  asset.settings.isScriptNavigation = {7, 0.4f, 15, 20, 180};
  asset.settings.isScripting.variables["Coins"] = 25;
  asset.settings.isScripting.components.push_back({"Chest", true, {{"Rare", true}}, "test"});
  asset.settings.isAudioSources["Open"].file = "Audio/Open.ogg";
  asset.settings.isAudioAnimationMarkers.push_back({1, 0.3f, "Open"});
  CHECK(prefab::Create(project, "Chest.prefab", asset));
  CHECK(prefab::Reference(project, project / "Assets/Prefabs/Chest.prefab") == "Chest.prefab");
  CHECK(prefab::MakeAssetReference(project, project / "Assets/Models/actor.glb") == "Models/actor.glb");
  const auto saved = prefab::Read(project, "Chest.prefab");
  CHECK(saved && saved->name == "Chest" && saved->settings.isGameplay.layer == 5 && !saved->settings.isGameplay.active);
  CHECK(saved->settings.isModelFile == asset.settings.isModelFile && saved->settings.isScale == 1.5f);
  CHECK(saved->settings.isSceneObjectId.empty());
  CHECK(saved->settings.isScriptNavigation == asset.settings.isScriptNavigation && !saved->settings.isNavigationEnabled);
  std::ifstream savedText(project / "Assets/Prefabs/Chest.prefab");
  const std::string raw((std::istreambuf_iterator<char>(savedText)), std::istreambuf_iterator<char>{});
  CHECK(raw.find("object-id") == raw.npos && raw.find("parent-id") == raw.npos && raw.find("prefab-link") == raw.npos);
  auto prefabYaml = YAML::Load(raw);
  prefabYaml["object"]["object-id"] = asset.settings.isSceneObjectId;
  prefabYaml["object"][YAML::PrefabLinkKey] = YAML::EncodePrefabLink(asset.settings);
  std::ofstream(project / "Assets/Prefabs/Copied.prefab") << YAML::Dump(prefabYaml);
  const auto copied = prefab::Read(project, "Copied.prefab");
  CHECK(copied && copied->settings.isSceneObjectId.empty() && !copied->settings.isPrefabLink);
  CHECK(saved->settings.isWorldPosition == asset.settings.isWorldPosition && saved->settings.isWorldRotation == asset.settings.isWorldRotation);
  CHECK(saved->settings.isScripting.variables == asset.settings.isScripting.variables);
  CHECK(saved->settings.isScripting.components.at(0).overrides.at("Rare") == ScriptValue(true));
  CHECK(saved->settings.isAudioSources.at("Open").file == "Audio/Open.ogg");
  CHECK(saved->settings.isAudioAnimationMarkers.at(0).event == "Open");
  asset.name = "Overwrite";
  CHECK(!prefab::Create(project, "Chest.prefab", asset) && prefab::Read(project, "Chest.prefab")->name == "Chest");
  CHECK(!prefab::Read(project, "Missing.prefab") && !prefab::Read(project, "../Prefabs/Chest.prefab"));
  CHECK(!prefab::Create(project, "C:/Outside.prefab", asset) && !prefab::Create(project, "CON.foo.prefab", asset));
  CHECK(!prefab::ResolveAsset(project, "Models/actor.glb:stream"));
  asset.settings.isModelFile = "Models/missing.glb";
  CHECK(!prefab::Create(project, "Invalid.prefab", asset));
  std::ofstream(project / "Assets/Prefabs/Bad.prefab") << "prefab-version: 99\nobject: {}\n";
  CHECK(!prefab::Read(project, "Bad.prefab"));
  std::ofstream(project / "Assets/Prefabs/Bad.prefab") << "prefab-version: 1\nname: Broken\nobject: {model-file: Models/actor.glb, position: [.inf, 0, 0], rotation: [0, 0, 0], scale: 1}\n";
  CHECK(!prefab::Read(project, "Bad.prefab"));
}

void TestPlaySceneAssets(const std::filesystem::path& project, const std::filesystem::path& demo) {
  namespace fs = std::filesystem;
  const auto folder = project / "Assets/Scenes";
  fs::create_directories(folder);
  fs::create_directories(project / "Assets/Models");
  std::ofstream(project / "Assets/Models/actor.glb") << "resident model reference";
  fs::copy_file(demo / "Assets/Scenes/SceneCheckpoint.scene.yml", folder / "Demo.scene.yml");
  std::ofstream(folder / "Lounge.scene.yml") << R"(scene-version: 1
objects:
  - model-file: Models/actor.glb
    object-name: Gate
    object-id: A0B1C2D3-0123-4567-89AB-CDEF01234567
    position: [2, 4, 6]
    rotation: [0, 15, 0]
    scale: 2
    gameplay: {tag: NPC, layer: 3, active: false}
    target-of-cameras: [FreeCam]
    script-navigation: {speed: 4, stopping-distance: 0.5, acceleration: 20, deceleration: 10, turn-speed: 180}
controlled-object: 1
cameras:
  - {camera-name: FreeCam, position: [0,1,6], view-azimuth: 0, view-elevation: -8, play-visibility-mask: 2147483648}
)";
  std::ofstream(folder / "Broken.scene.yml") << "scene-version: [1]\nobjects: []\n";
  std::ofstream(folder / "UnknownVersion.scene.yml") << "scene-version: 2\nobjects: []\n";
  std::ofstream(folder / "UnknownField.scene.yml") << "scene-version: 1\nobjects: []\nunknown: []\n";
  fs::create_directories(project / "Assets/Levels");
  std::ofstream(project / "Assets/Levels/A.glb") << "test level";
  std::ofstream(folder / "NoLevel.scene.yml") << "scene-version: 1\nobjects: []\nlevels: []\n";
  std::ofstream(folder / "NewLevel.scene.yml") << "scene-version: 1\nobjects: []\nlevels: [Levels/A.glb]\n";
  std::ofstream(folder / "BadLevel.scene.yml") << "scene-version: 1\nobjects: []\nlevels: [Levels/Missing.glb]\n";
  std::ofstream(folder / "DuplicateLevel.scene.yml") << "scene-version: 1\nobjects: []\nlevels: [Levels/A.glb, Levels/a.glb]\n";
  std::ofstream(folder / "NullLevels.scene.yml") << "scene-version: 1\nobjects: []\nlevels: null\n";
  std::ofstream(folder / "BadCamera.scene.yml") << "scene-version: 1\nobjects: []\nactive-camera: 1\n";
  std::ofstream(folder / "Outside.scene.yml") << "scene-version: 1\nobjects: [{model-file: ../outside.glb, position: [0,0,0], rotation: [0,0,0], scale: 1}]\n";
  std::ofstream(folder / "InvalidPose.scene.yml") << "scene-version: 1\nobjects: [{model-file: Models/actor.glb, position: [0,0,0], rotation: [0,0,0], scale: .nan}]\n";
  std::ofstream(folder / "Empty.scene.yml") << "scene-version: 1\nobjects: []\n";
  std::ofstream(folder / "Oversized.scene.yml") << std::string(512 * 1024 + 1, ' ');
  {
    std::ifstream source(folder / "Lounge.scene.yml");
    const std::string input((std::istreambuf_iterator<char>(source)), std::istreambuf_iterator<char>{});
    auto duplicate = YAML::Load(input);
    auto row = YAML::Clone(duplicate["objects"][0]);
    row.remove("target-of-cameras");
    row["object-id"] = "a0b1c2d3-0123-4567-89ab-cdef01234567";
    duplicate["objects"].push_back(row);
    std::ofstream(folder / "DuplicateIdentity.scene.yml") << YAML::Dump(duplicate);
    auto invalid = YAML::Load(input);
    invalid["objects"][0]["object-id"] = YAML::Node(YAML::NodeType::Null);
    std::ofstream(folder / "InvalidIdentity.scene.yml") << YAML::Dump(invalid);
  }
  fs::create_directories(project / "Assets/Audio");
  std::ofstream(project / "Assets/Audio/A.wav") << "asset reference only";
  std::ofstream(project / "Assets/Audio/B.OGG") << "asset reference only";
  std::ofstream(project / "Assets/Audio/Invalid.txt") << "unsupported";
  const auto writeSounds = [&](std::string_view name, std::string_view yaml) {
    std::ofstream(folder / (std::string(name) + ".scene.yml")) << "scene-version: 1\nobjects: []\nsound-assets: " << yaml;
  };
  writeSounds("SoundVariants", "{Cue: [Audio/A.wav, Audio/B.OGG]}");
  writeSounds("EmptySounds", "{}");
  writeSounds("NullSounds", "null");
  writeSounds("SoundEmptyVariants", "{Cue: []}");
  writeSounds("SoundInvalidId", "{'bad cue': [Audio/A.wav]}");
  writeSounds("SoundMissing", "{Cue: [Audio/Missing.wav]}");
  writeSounds("SoundOutside", "{Cue: [Audio/../../escaped.wav]}");
  writeSounds("SoundWrongFormat", "{Cue: [Audio/Invalid.txt]}");
  writeSounds("SoundDuplicateId", "{Cue: [Audio/A.wav], Cue: [Audio/B.OGG]}");
  writeSounds("SoundDuplicatePath", "{Cue: [Audio/A.wav, Audio/a.wav]}");
  writeSounds("SoundTooManyVariants", "{Cue: [1, 2, 3, 4, 5, 6, 7, 8, 9]}");
  const auto catalog = play_scene::ReadCatalog(project);
  CHECK(catalog.size() == 6 && catalog.contains("Empty") && catalog.contains("Lounge"));
  CHECK(catalog.at("Empty").soundAssets.empty() && catalog.at("EmptySounds").soundAssets.empty());
  const auto& variants = catalog.at("SoundVariants").soundAssets.at("Cue").files;
  const auto asPath = [](const std::string& text) { return fs::path(std::u8string(text.begin(), text.end())); };
  CHECK(variants.size() == 2 && fs::equivalent(asPath(variants[0]), project / "Assets/Audio/A.wav"));
  CHECK(fs::equivalent(asPath(variants[1]), project / "Assets/Audio/B.OGG"));
  CHECK(!catalog.at("Empty").levels);
  CHECK(catalog.at("NoLevel").levels && catalog.at("NoLevel").levels->empty());
  CHECK(catalog.at("NewLevel").levels == std::vector<std::string>{"Levels/A.glb"});
  const auto& lounge = catalog.at("Lounge");
  const auto& gate = lounge.objects.at(0);
  CHECK(lounge.controlled == 1 && lounge.cameras.at(0).csCamName == "FreeCam");
  CHECK(lounge.cameras.at(0).csPlayVisibilityMask == LayerBit(31));
  CHECK(gate.isWorldPosition == glm::vec3(2, 4, 6) && gate.isScale == 2 && gate.isWorldRotation.y == 15);
  CHECK(gate.isObjectName == "Gate" && gate.isGameplay.tag == "NPC" && gate.isGameplay.layer == 3 && !gate.isGameplay.active);
  CHECK(gate.eisCameraNames == std::vector<std::string>{"FreeCam"});
  CHECK(gate.isScriptNavigation.speed == 4 && gate.isScriptNavigation.stoppingDistance == 0.5f && gate.isScriptNavigation.acceleration == 20 && gate.isScriptNavigation.deceleration == 10 && gate.isScriptNavigation.turnSpeed == 180);
  CHECK(gate.isSceneObjectId == "a0b1c2d3-0123-4567-89ab-cdef01234567");
  const auto demoCatalog = play_scene::ReadCatalog(demo);
  CHECK(demoCatalog.contains("GameUIPreview") && demoCatalog.at("GameUIPreview").ui.size() == 19);
  CHECK(demoCatalog.contains("SceneCheckpoint"));
  CHECK(demoCatalog.at("LevelDust").levels == std::vector<std::string>{"Levels/de_dust.glb"});
  CHECK(demoCatalog.at("LevelDust").soundAssets.at("SandSteps").files.size() == 2);
  const auto& arrival = demoCatalog.at("LevelDust").objects.at(0).isAudioSources.at("Arrival");
  CHECK(arrival.asset == "SandSteps" && arrival.playOnStart);
  CHECK(demoCatalog.at("LevelZone").levels == std::vector<std::string>{"Levels/level5_zone1_level_design_2002.glb"});
  const auto dust = demo / "Assets/Levels/de_dust.glb";
  const auto zone = demo / "Assets/Levels/level5_zone1_level_design_2002.glb";
  std::uintmax_t budget = fs::file_size(dust) + fs::file_size(zone);
  CHECK(!play_scene::ReserveLevelImport(project / "Assets/Levels/A.glb", budget));
  const auto brokenLevel = project / "Assets/Levels/BrokenHeader.glb";
  std::ofstream(brokenLevel, std::ios::binary).write("glTF\x02\0\0\0\x20\0\0\0", 12);
  CHECK(!play_scene::ReserveLevelImport(brokenLevel, budget));
  CHECK(play_scene::ReserveLevelImport(dust, budget) && budget == fs::file_size(zone));
  CHECK(play_scene::ReserveLevelImport(zone, budget) && budget == 0);
  CHECK(!play_scene::ReserveLevelImport(dust, budget));
  CHECK(demoCatalog.at("SceneCheckpoint").objects.at(0).isScripting.components.at(0).classId == "Example.SceneSwitch");
  CHECK(play_scene::ReadCatalog({}).empty());
}

class SceneTransitionProbe final : public ScriptBehaviour {
public:
  void OnAwake(ScriptContext& ctx) override { ctx.EmitAudioEvent("awake:" + ctx.Scene().GetCurrentSceneName()); }
  void OnStart(ScriptContext& ctx) override {
    auto scene = ctx.Scene();
    ctx.EmitAudioEvent("start:" + scene.GetCurrentSceneName());
    if (scene.IsSceneLoaded("@entry")) {
      CHECK(ctx.SaveData().Set("Visits", 1));
      const auto api = ctx.Rendering();
      CHECK(api.GetEnvironmentOverrides() && !api.GetEnvironmentOverrides()->fogDensity);
      CHECK(api.IsVisible(ctx.Self()) && api.SetVisible(ctx.Self(), false));
      CHECK(api.SetMaterialColor(ctx.Self(), {0.5f, 0.6f, 0.7f}));
      ScriptEnvironmentOverrides environment{.fogDensity = 0.02f, .mainLightIntensity = 0.0f,
          .skyboxVisible = false, .pointLights = std::vector<ScriptPointLight>(MaxScriptPointLights),
          .fogEnabled = false, .fogColor = glm::vec3(0.25f, 0.5f, 0.75f), .ambientLight = glm::vec3(0)};
      environment.pointLights->front().position = {2, 4, 6};
      CHECK(api.SetEnvironmentOverrides(environment));
      auto invalid = environment;
      invalid.pointLights->emplace_back();
      CHECK(!api.SetEnvironmentOverrides(invalid));
      invalid = environment;
      invalid.pointLights->back().range = 0;
      CHECK(!api.SetEnvironmentOverrides(invalid));
      invalid = environment;
      invalid.pointLights->back().position.x = std::numeric_limits<float>::infinity();
      CHECK(!api.SetEnvironmentOverrides(invalid));
      CHECK(api.GetEnvironmentOverrides()->pointLights == environment.pointLights);
      CHECK(api.SetEnvironmentOverrides({.pointLights = std::vector<ScriptPointLight>{}}));
      CHECK(api.GetEnvironmentOverrides()->pointLights && api.GetEnvironmentOverrides()->pointLights->empty());
      CHECK(api.SetEnvironmentOverrides(environment));
      CHECK(!api.SetEnvironmentOverrides({.fogDensity = 0.11f}));
      CHECK(!api.SetEnvironmentOverrides({.fogEnabled = true, .fogColor = glm::vec3(NAN)}));
      CHECK(!api.SetEnvironmentOverrides({.fogColor = glm::vec3(INFINITY)}));
      CHECK(!api.SetEnvironmentOverrides({.ambientLight = glm::vec3(-0.1f)}));
      CHECK(!api.SetEnvironmentOverrides({.ambientLight = glm::vec3(1.1f)}));
      const auto atmosphere = api.GetEnvironmentOverrides();
      CHECK(atmosphere->fogEnabled == false && atmosphere->fogColor == environment.fogColor &&
            atmosphere->ambientLight == environment.ambientLight);
      CHECK(!api.SetEnvironmentOverrides({.mainLightColor = glm::vec3(std::numeric_limits<float>::quiet_NaN())}));
      CHECK(api.GetEnvironmentOverrides()->mainLightIntensity == 0 && api.GetEnvironmentOverrides()->skyboxVisible == false);
    } else {
      CHECK(scene.IsSceneLoaded("Arena") && scene.GetSceneLoadState() == ScriptSceneLoadState::Succeeded);
      CHECK(ctx.SaveData().Get<int>("Visits") == 1);
      CHECK(ctx.Rendering().IsVisible(ctx.Self()));
      CHECK(ctx.Rendering().GetMaterialColor(ctx.Self()) == glm::vec3(1));
      const auto state = ctx.Rendering().GetEnvironmentOverrides();
      CHECK(state && !state->fogDensity && !state->mainLightColor && !state->mainLightIntensity && !state->skyboxVisible && !state->pointLights);
      CHECK(!state->fogEnabled && !state->fogColor && !state->ambientLight);
      CHECK(ctx.Rendering().SetEnvironmentOverrides({.skyboxVisible = true}));
      CHECK(ctx.Rendering().ClearEnvironmentOverrides() && !ctx.Rendering().GetEnvironmentOverrides()->skyboxVisible);
      CHECK(ctx.Time().GetGameTime() > 0);
      CHECK(!ctx.Input().IsKeyPressed(295));
    }
  }
  void OnUpdate(ScriptContext& ctx, float) override {
    auto scene = ctx.Scene();
    if (scene.IsSceneLoaded("@entry") && mUpdates++ == 0) {
      CHECK(!scene.LoadScene("../Arena") && !scene.LoadScene("") && !scene.LoadScene("Unknown"));
      CHECK(scene.GetSceneLoadState() == ScriptSceneLoadState::Idle);
      CHECK(scene.LoadScene("Broken") && !scene.LoadScene("Arena"));
      CHECK(scene.IsSceneLoaded("@entry") && scene.GetSceneLoadState() == ScriptSceneLoadState::Queued);
    } else if (scene.IsSceneLoaded("@entry")) {
      CHECK(scene.GetSceneLoadState() == ScriptSceneLoadState::Failed);
      CHECK(ctx.Rendering().GetEnvironmentOverrides()->fogDensity == 0.02f);
      CHECK(ctx.Rendering().GetEnvironmentOverrides()->fogEnabled == false);
      CHECK(!ctx.Rendering().IsVisible(ctx.Self()));
      CHECK(ctx.Rendering().GetMaterialColor(ctx.Self()) == glm::vec3(0.5f, 0.6f, 0.7f));
      CHECK(ctx.Rendering().GetEnvironmentOverrides()->pointLights->size() == MaxScriptPointLights);
      CHECK(ctx.Timer().SetTimer("OldTimer", 0.1f, false));
      CHECK(ctx.Events().Emit("OldEvent"));
      CHECK(!scene.LoadScene(SceneReference{}) && scene.LoadScene(SceneReference{"Arena"}));
    } else if (!mUpdates++) {
      CHECK(scene.ReloadScene());
    }
  }
  void OnDisable(ScriptContext& ctx) override { ctx.EmitAudioEvent("disable:" + ctx.Scene().GetCurrentSceneName()); }
  void OnDestroy(ScriptContext& ctx) override {
    ctx.EmitAudioEvent("destroy:" + ctx.Scene().GetCurrentSceneName());
    CHECK(!ctx.Scene().ReloadScene());
    CHECK(!ctx.Rendering().IsVisible(ctx.Self()) && !ctx.Rendering().SetVisible(ctx.Self(), true));
    CHECK(!ctx.Rendering().GetMaterialColor(ctx.Self()) && !ctx.Rendering().SetMaterialColor(ctx.Self(), glm::vec3(1)));
    CHECK(!ctx.Rendering().GetEnvironmentOverrides() && !ctx.Rendering().SetEnvironmentOverrides({.fogDensity = 0.03f}));
  }
  void OnEvent(ScriptContext&, const ScriptEvent&) override { CHECK(false); }
  void OnTimer(ScriptContext&, std::string_view) override { CHECK(false); }
private:
  int mUpdates = 0;
};

void TestSceneTransitions(const std::filesystem::path& project) {
  ScriptRegistry registry;
  CHECK(registry.Register<SceneTransitionProbe>("Switch", "Switch"));
  ScriptRuntime runtime;
  TestActorState entry, arena, reloaded;
  auto binding = [](TestActorState& actor) {
    ScriptBinding result{&actor, std::make_unique<TestActor>(actor), {}, "Owner"};
    result.settings.components.push_back({"Switch", true, {}});
    std::vector<ScriptBinding> bindings;
    bindings.push_back(std::move(result));
    return bindings;
  };
  auto module = std::make_shared<int>(1);
  const std::weak_ptr<int> lease = module;
  int attempts = 0, preparedActors = 0;
  bool published = false;
  ScriptWorld world;
  world.projectDirectory = project;
  world.hasScene = [](auto name) { return name == "@entry" || name == "Arena" || name == "Broken"; };
  world.prepareScene = [&](auto name) -> std::optional<PreparedScriptScene> {
    CHECK(!lease.expired());
    ++attempts;
    if (name == "Broken") return {};
    CHECK(name == "Arena");
    return PreparedScriptScene{binding(attempts == 2 ? arena : reloaded), [&] {
      const auto& outgoing = attempts == 2 ? entry : arena;
      CHECK(outgoing.events.back().starts_with("destroy:"));
      published = true;
    }};
  };
  world.prepareInitialActors = [&] { CHECK(preparedActors++ == 0 || published); };
  runtime.Start(registry, binding(entry), {}, std::move(module), std::move(world));
  const auto oldId = runtime.FindOwner(&entry);
  CHECK(oldId && preparedActors == 1 && !lease.expired());
  ScriptInputState state;
  state.pressed.insert(295);
  runtime.SetInput(state);
  runtime.Tick(0.125f);
  CHECK(attempts == 0 && !runtime.FlushSceneChange() && attempts == 1);
  CHECK(entry.events.size() == 2 && runtime.FindOwner(&entry) == oldId);
  runtime.Tick(0.125f);
  CHECK(attempts == 1 && runtime.FlushSceneChange() && attempts == 2);
  CHECK(preparedActors == 2 && !runtime.FindOwner(&entry) && runtime.FindOwner(&arena).generation != oldId.generation);
  CHECK(entry.events == (std::vector<std::string>{"awake:@entry", "start:@entry", "disable:@entry", "destroy:@entry"}));
  CHECK(arena.events == (std::vector<std::string>{"awake:Arena", "start:Arena"}));
  runtime.Tick(0.125f);
  runtime.DispatchEvents();
  runtime.DispatchTimers();
  CHECK(runtime.FlushSceneChange() && attempts == 3 && preparedActors == 3);
  CHECK(runtime.FindOwner(&reloaded) && !runtime.FindOwner(&arena));
  runtime.Tick(0.125f); // Queue another reload. Stop cancels it.
  runtime.Stop();
  CHECK(!runtime.FlushSceneChange() && attempts == 3 && lease.expired());
}

class IncrementalSceneProbe final : public ScriptBehaviour {
public:
  void OnStart(ScriptContext& ctx) override {
    const auto scene = ctx.Scene();
    if (scene.IsSceneLoaded("Arena")) {
      CHECK(scene.GetSceneLoadState() == ScriptSceneLoadState::Succeeded && scene.GetSceneLoadingProgress() == 1);
      CHECK(!ctx.FindGameObject("Outgoing"));
      ctx.EmitAudioEvent("arrived");
      return;
    }
    CHECK(scene.GetSceneLoadState() == ScriptSceneLoadState::Idle && scene.GetSceneLoadingProgress() == 0);
    CHECK(!scene.LoadSceneAsync(SceneReference{}) && !scene.LoadSceneAsync("../Arena"));
    CHECK(!scene.LoadSceneAsync("Unknown"));
    CHECK(scene.LoadSceneAsync("Broken") && !scene.LoadScene("Arena"));
    CHECK(scene.GetSceneLoadState() == ScriptSceneLoadState::Queued && scene.GetSceneLoadingProgress() == 0);
    ctx.Time().PauseGame();
    mBorrowed = scene;
  }
  void OnPausedUpdate(ScriptContext& ctx, float) override {
    const auto scene = ctx.Scene();
    if (!scene.IsSceneLoaded("@entry")) return;
    CHECK(mBorrowed && mBorrowed->GetSceneLoadingProgress() == 0 && !mBorrowed->LoadSceneAsync("Arena"));
    if (scene.GetSceneLoadState() == ScriptSceneLoadState::Failed) {
      CHECK(scene.GetSceneLoadingProgress() == 0 && scene.LoadSceneAsync(SceneReference{"Arena"}));
    } else {
      CHECK(scene.GetSceneLoadState() == ScriptSceneLoadState::Preparing);
      CHECK(!scene.ReloadScene() && !scene.LoadSceneAsync("Arena"));
      const auto percent = static_cast<int>(100 * scene.GetSceneLoadingProgress());
      ctx.EmitAudioEvent("progress:" + std::to_string(percent));
    }
  }
  void OnDestroy(ScriptContext& ctx) override {
    CHECK(!ctx.Scene().LoadSceneAsync("Arena"));
    ctx.EmitAudioEvent("end:" + ctx.Scene().GetCurrentSceneName());
  }
private:
  std::optional<SceneApi> mBorrowed;
};

void TestIncrementalScenes() {
  auto binding = [](TestActorState& actor, const char* name) {
    ScriptBinding result{&actor, std::make_unique<TestActor>(actor), {}, name};
    result.settings.components.push_back({"Incremental", true, {}});
    std::vector<ScriptBinding> bindings;
    bindings.push_back(std::move(result));
    return bindings;
  };
  ScriptRegistry registry;
  CHECK(registry.Register<IncrementalSceneProbe>("Incremental", "Incremental"));
  for (const bool cancel : {false, true}) {
    ScriptRuntime runtime;
    TestActorState entry, arena;
    int requests = 0, batches = 0;
    std::weak_ptr<int> staging;
    ScriptWorld world;
    world.hasScene = [](auto name) { return name == "@entry" || name == "Broken" || name == "Arena"; };
    world.prepareScene = [](auto) -> std::optional<PreparedScriptScene> { CHECK(false); return {}; };
    world.beginScenePreparation = [&](auto name) -> ScriptScenePreparation {
      ++requests;
      if (name == "Broken") return [](std::size_t) -> std::optional<ScriptScenePreparationStep> { return {}; };
      CHECK(name == "Arena");
      auto marker = std::make_shared<int>();
      staging = marker;
      return [&, marker](std::size_t budget) -> std::optional<ScriptScenePreparationStep> {
        CHECK(budget == 16 && runtime.IsPaused());
        ++batches;
        if (batches < 3) return ScriptScenePreparationStep{batches * 0.25f};
        return ScriptScenePreparationStep{1.0f, PreparedScriptScene{binding(arena, "Incoming"), [&] {
          CHECK(entry.events.back() == "end:@entry");
        }}};
      };
    };
    runtime.Start(registry, binding(entry, "Outgoing"), {}, {}, std::move(world));
    const auto oldId = runtime.FindOwner(&entry);
    CHECK(requests == 0 && !runtime.FlushSceneChange() && requests == 1);
    runtime.Tick(ScriptFixedStep);
    CHECK(runtime.IsPaused() && entry.events.back() == "progress:0");
    CHECK(!runtime.FlushSceneChange()); // Failed step; old scene keeps running.
    runtime.Tick(ScriptFixedStep);
    CHECK(!runtime.FlushSceneChange() && requests == 2 && !staging.expired());
    CHECK(!runtime.FlushSceneChange() && batches == 1 && runtime.FindOwner(&entry) == oldId);
    runtime.Tick(ScriptFixedStep);
    CHECK(entry.events.back() == "progress:25" && !runtime.FindOwner(&arena));
    if (!cancel) {
      CHECK(!runtime.FlushSceneChange() && batches == 2);
      runtime.Tick(ScriptFixedStep);
      CHECK(entry.events.back() == "progress:50");
      CHECK(runtime.FlushSceneChange() && batches == 3 && staging.expired());
      CHECK(!runtime.FindOwner(&entry) && runtime.FindOwner(&arena).generation != oldId.generation);
      CHECK(arena.events == std::vector<std::string>{"arrived"} && runtime.IsPaused());
    }
    runtime.Stop();
    CHECK(staging.expired() && !runtime.FlushSceneChange());
    if (cancel) CHECK(arena.events.empty() && entry.events.back() == "end:@entry");
  }
}

struct PersistentProbeState {
  GameObjectId kept, hidden, doomed, transient;
  int starts = 0, destroys = 0, ticks = 0;
  bool failNext = false;
} gPersistent;

class PersistentProbe final : public ScriptBehaviour {
public:
  void OnStart(ScriptContext& ctx) override {
    auto& p = gPersistent;
    if (ctx.Self() == p.kept) {
      ++p.starts;
      CHECK(ctx.Scene().SetPersistent(ctx.Self()));
      CHECK(ctx.SetVariable("Counter", 9));
      CHECK(ctx.SetActorLocation({2,3,4}));
      CHECK(ctx.Timer().SetTimer("Keep", 0.1f, false));
    }
  }
  void OnUpdate(ScriptContext& ctx, float) override { if (ctx.Self() == gPersistent.kept) ++gPersistent.ticks; }
  void OnTimer(ScriptContext& ctx, std::string_view name) override {
    CHECK(name == "Keep" && ctx.Scene().IsSceneLoaded("Arena"));
    ctx.EmitAudioEvent("timer:retained");
  }
  void OnDestroy(ScriptContext& ctx) override {
    if (ctx.Self() == gPersistent.kept) ++gPersistent.destroys;
    CHECK(!ctx.Scene().SetPersistent(ctx.Self()));
  }
};

class PersistentCoordinator final : public ScriptBehaviour {
public:
  void OnStart(ScriptContext& ctx) override {
    auto& p = gPersistent;
    if (!ctx.Scene().IsSceneLoaded("@entry")) return;
    CHECK(!ctx.Scene().SetPersistent(ctx.Self()));
    p.kept = ctx.Scene().Spawn("Kept");
    p.hidden = ctx.Scene().Spawn("Hidden");
    p.doomed = ctx.Scene().Spawn("Doomed");
    p.transient = ctx.Scene().Spawn("Transient");
    CHECK(p.kept && p.hidden && p.doomed && p.transient && !ctx.Scene().SetPersistent(p.kept));
  }
  void OnUpdate(ScriptContext& ctx, float) override {
    auto& p = gPersistent;
    const auto scene = ctx.Scene();
    auto objects = ctx.GameObject();
    if (scene.IsSceneLoaded("@entry")) {
      if (mFrame++ == 0) {
        CHECK(!scene.SetPersistent(p.transient) && !objects.SetParent(p.transient, p.kept));
        CHECK(scene.SetPersistent(p.hidden) && objects.SetActive(p.hidden, false));
        CHECK(scene.SetPersistent(p.doomed) && objects.Destroy(p.doomed, 0.15f));
        CHECK(scene.LoadScene("Arena"));
      } else {
        CHECK(scene.GetSceneLoadState() == ScriptSceneLoadState::Failed && objects.Exists(p.kept));
        CHECK(scene.LoadScene("Arena"));
      }
    } else {
      CHECK(!objects.Exists(p.transient));
      if (!p.failNext || mFrame++ > 0) return;
      CHECK(objects.Exists(p.hidden) && !objects.IsActive(p.hidden));
      if (p.starts == 1 && p.destroys == 0) {
        CHECK(objects.GetVariable<int>(p.kept, "Counter") == 9);
        CHECK(objects.GetLocation(p.kept) == glm::vec3(2,3,4));
      }
      if (p.failNext) {
        CHECK(scene.SetPersistent(p.kept, false) && objects.Exists(p.kept));
        CHECK(scene.ReloadScene());
      }
    }
  }
private:
  int mFrame = 0;
};

void TestPersistentScenes() {
  gPersistent = {};
  ScriptRegistry registry;
  CHECK(registry.Register<PersistentProbe>("Persistent", "Persistent"));
  CHECK(registry.Register<PersistentCoordinator>("Coordinator", "Coordinator"));
  TestActorState entry, arena, kept, hidden, doomed, transient;
  kept.persistenceSupported = hidden.persistenceSupported = doomed.persistenceSupported = true;
  auto bind = [](TestActorState& actor, std::string_view name, const char* type) {
    ScriptBinding binding{&actor, std::make_unique<TestActor>(actor), {}, std::string(name)};
    binding.settings.components.push_back({type, true, {}});
    binding.settings.variables["Counter"] = 0;
    return binding;
  };
  ScriptWorld world;
  world.supportsPersistentObjects = true;
  world.hasScene = [](auto name) { return name == "@entry" || name == "Arena"; };
  world.hide = [](const void*, bool) {};
  world.despawn = [&](const void* owner) { CHECK(owner == &doomed); };
  world.spawn = [&](auto name, auto) -> std::optional<ScriptBinding> {
    auto& actor = name == "Kept" ? kept : name == "Hidden" ? hidden : name == "Doomed" ? doomed : transient;
    return bind(actor, name, "Persistent");
  };
  int attempted = 0, published = 0;
  world.prepareScene = [&](auto) -> std::optional<PreparedScriptScene> {
    ++attempted;
    std::vector<ScriptBinding> bindings;
    bindings.push_back(bind(arena, "Arena", "Coordinator"));
    return PreparedScriptScene{std::move(bindings), [&] { ++published; }, {},
      [&](std::span<const PersistentScriptObject> retained) {
        CHECK(retained.size() == (attempted < 3 ? 3 : 1));
        CHECK(std::ranges::any_of(retained, [&](const auto& a) { return a.ownerKey == &hidden && !a.active; }));
        if (attempted < 3) CHECK(std::ranges::any_of(retained, [&](const auto& a) { return a.ownerKey == &kept && a.active; }));
        return attempted != 1;
      }};
  };
  ScriptRuntime runtime;
  std::vector<ScriptBinding> initial;
  initial.push_back(bind(entry, "Entry", "Coordinator"));
  runtime.Start(registry, std::move(initial), {}, {}, std::move(world));
  CHECK(runtime.FlushCommands());
  // Start spawned components before the coordinator tries to resolve their state.
  runtime.Tick(0.01f);
  CHECK(runtime.FlushCommands());
  CHECK(!runtime.FlushSceneChange() && published == 0 && runtime.FindOwner(&kept) == gPersistent.kept);
  runtime.Tick(0.01f);
  CHECK(runtime.FlushSceneChange() && published == 1);
  CHECK(runtime.FindOwner(&kept) == gPersistent.kept && runtime.FindOwner(&hidden) == gPersistent.hidden);
  CHECK(!runtime.FindOwner(&entry) && !runtime.FindOwner(&transient));
  runtime.Tick(0.1f);
  runtime.DispatchTimers();
  CHECK(kept.events == std::vector<std::string>{"timer:retained"});
  CHECK(gPersistent.starts == 1 && gPersistent.destroys == 0 && gPersistent.ticks > 0);
  runtime.Tick(0.1f);
  CHECK(runtime.FlushCommands() && !runtime.FindOwner(&doomed));
  gPersistent.failNext = true;
  runtime.Tick(0.01f);
  CHECK(runtime.FlushSceneChange() && published == 2 && !runtime.FindOwner(&kept));
  runtime.Stop(false);
  CHECK(gPersistent.destroys == 1 && !runtime.FindOwner(&kept) && !runtime.FindOwner(&hidden));
}

struct PersistentTreeTest {
  GameObjectId root, child, leaf;
  GameObjectReference link;
  int visits = 0;
} gPersistentTree;

class PersistentTreeDriver final : public ScriptBehaviour {
public:
  void OnStart(ScriptContext& ctx) override {
    auto& test = gPersistentTree;
    if (ctx.Scene().IsSceneLoaded("@entry")) test.root = ctx.Instantiate("Tree.prefab");
    else ++test.visits;
  }
  void OnUpdate(ScriptContext& ctx, float) override {
    auto& test = gPersistentTree;
    const auto objects = ctx.GameObject();
    const auto scene = ctx.Scene();
    if (scene.IsSceneLoaded("@entry")) {
      if (scene.GetSceneLoadState() == ScriptSceneLoadState::Failed) {
        CHECK(objects.Resolve(test.link) == test.child && objects.GetParent(test.child) == test.root);
        CHECK(scene.LoadScene("Arena"));
        return;
      }
      test.child = objects.GetChildren(test.root).at(0);
      test.leaf = objects.GetChildren(test.child).at(0);
      test.link = objects.GetVariable<GameObjectReference>(test.root, "Child").value();
      CHECK(objects.Resolve(test.link) == test.child);
      CHECK(!scene.SetPersistent(test.child));
      CHECK(objects.SetParent(test.root, ctx.Self()) && !scene.SetPersistent(test.root));
      CHECK(scene.LoadScene("Arena"));
      // Leave the tree unparented after both queued changes are committed.
      CHECK(objects.SetParent(test.root, {}));
      return;
    }
    if (test.visits == 1) {
      CHECK(objects.GetChildren(test.root) == std::vector<GameObjectId>{test.child});
      CHECK(objects.GetParent(test.leaf) == test.child && !objects.IsActive(test.leaf));
      CHECK(objects.Resolve(test.link) == test.child);
      CHECK(!objects.SetParent(test.child, {}) && !objects.SetParent(ctx.Self(), test.root));
      CHECK(!scene.SetPersistent(test.child, false));
      CHECK(objects.SetLocation(test.root, {4,0,0}));
      CHECK(objects.GetLocation(test.child) == glm::vec3(4,1,0));
      CHECK(objects.Destroy(test.child) && scene.ReloadScene());
    } else if (test.visits == 2) {
      CHECK(objects.Exists(test.root) && objects.GetChildren(test.root).empty());
      CHECK(!objects.Resolve(test.link) && objects.Exists(test.leaf) && !objects.GetParent(test.leaf));
      CHECK(scene.SetPersistent(test.root, false) && scene.SetPersistent(test.leaf, false));
      CHECK(scene.ReloadScene());
    } else CHECK(!objects.Exists(test.root) && !objects.Exists(test.leaf));
  }
};

// A script on the root tags the group on a later callback, after the queued
// parent changes have settled, but before the next scene attempt.
class PersistentTreeMarker final : public ScriptBehaviour {
public:
  void OnLateUpdate(ScriptContext& ctx, float) override {
    if (!ctx.Scene().IsSceneLoaded("@entry")) return;
    if (!checked) {
      CHECK(!ctx.Scene().SetPersistent(ctx.Self())); // Queued reparenting still pending.
      checked = true;
    } else CHECK(ctx.Scene().SetPersistent(ctx.Self()));
  }
private:
  bool checked = false;
};

void TestPersistentTree() {
  gPersistentTree = {};
  TestActorState entry, arena, root, child, leaf;
  root.persistenceSupported = child.persistenceSupported = leaf.persistenceSupported = true;
  child.location.y = 1;
  leaf.location.y = 2;
  ScriptRegistry registry;
  CHECK(registry.Register<PersistentTreeDriver>("TreeDriver", "Tree Driver"));
  CHECK(registry.Register<PersistentTreeMarker>("TreeMarker", "Tree Marker"));
  const auto bind = [](TestActorState& state, std::string name, std::string type = {}) {
    ScriptBinding binding{&state, std::make_unique<TestActor>(state), {}, std::move(name)};
    if (!type.empty()) binding.settings.components.push_back({std::move(type), true, {}});
    return binding;
  };
  const auto key = scene_object_ids::New();
  ScriptWorld world;
  world.supportsPersistentObjects = true;
  world.hasScene = [](auto name) { return name == "@entry" || name == "Arena"; };
  world.preparePrefab = [&](auto, auto, auto) -> std::optional<PreparedScriptPrefab> {
    PreparedScriptPrefab prefab{bind(root, "Root", "TreeMarker"), [] {}};
    prefab.binding.settings.variables["Child"] = GameObjectReference{key};
    auto branch = bind(child, "Child");
    branch.initialParent = 0;
    branch.sceneObjectId = key;
    auto tip = bind(leaf, "Leaf");
    tip.gameplay.active = false;
    tip.initialParent = 1;
    prefab.descendants.push_back(std::move(branch));
    prefab.descendants.push_back(std::move(tip));
    return prefab;
  };
  int attempts = 0;
  world.prepareScene = [&](auto) -> std::optional<PreparedScriptScene> {
    ++attempts;
    std::vector<ScriptBinding> bindings;
    bindings.push_back(bind(arena, "Arena", "TreeDriver"));
    if (attempts == 1) return {}; // Let the test settle pending links first.
    if (attempts == 2) bindings.front().sceneObjectId = key;
    return PreparedScriptScene{std::move(bindings), [] {}, {}, [&](auto retained) {
      CHECK(retained.size() == (attempts == 3 ? 3 : 2));
      CHECK(std::ranges::any_of(retained, [&](const auto& member) { return member.ownerKey == &leaf && !member.active; }));
      return true;
    }};
  };
  ScriptRuntime runtime;
  std::vector<ScriptBinding> initial;
  initial.push_back(bind(entry, "Entry", "TreeDriver"));
  runtime.Start(registry, std::move(initial), {}, {}, std::move(world));
  CHECK(runtime.FlushCommands());
  runtime.Tick(.01f);
  runtime.DispatchLateUpdate();
  runtime.FlushCommands();
  CHECK(!runtime.FlushSceneChange() && attempts == 1);
  runtime.Tick(.01f);
  runtime.DispatchLateUpdate();
  CHECK(!runtime.FlushSceneChange() && attempts == 2);
  CHECK(runtime.FindOwner(&root) == gPersistentTree.root);
  runtime.Tick(.01f);
  CHECK(runtime.FlushSceneChange() && attempts == 3);
  runtime.Tick(.01f);
  CHECK(runtime.FlushSceneChange() && attempts == 4 && !runtime.FindOwner(&child));
  runtime.Tick(.01f);
  CHECK(runtime.FlushSceneChange() && attempts == 5 && !runtime.FindOwner(&root));
  runtime.Tick(.01f);
  runtime.Stop(false);
}

struct PrefabRunState {
  GameObjectId root, placed, missing, cancelled, inactive, badParent, notPublished;
  int begun = 0, ended = 0, published = 0, despawned = 0;
} gPrefabRun;

class PrefabDriver final : public ScriptComponent {
public:
  void BeginPlay(ScriptContext& ctx) override {
    auto& p = gPrefabRun;
    p.root = ctx.Instantiate("Chest.prefab");
    p.placed = ctx.Scene().Instantiate("Chest.prefab", {6, 8, 10}, {0, 90, 0}, ctx.Self());
    p.missing = ctx.Instantiate("Missing.prefab");
    p.cancelled = ctx.Instantiate("Chest.prefab", {7, 8, 9});
    p.inactive = ctx.Instantiate("Inactive.prefab");
    p.badParent = ctx.Instantiate("Dynamic.prefab", {0, 0, 0}, {0, 0, 0}, ctx.Self());
    p.notPublished = ctx.Instantiate("Throws.prefab");
    CHECK(p.root && p.placed && p.missing && p.cancelled && p.inactive && p.badParent && p.notPublished);
    CHECK(ctx.Destroy(p.cancelled) && !ctx.Exists(p.root));
    CHECK(!ctx.Instantiate("Chest.prefab", {NAN, 0, 0}));
    CHECK(!ctx.Instantiate("Chest.prefab", {0, 0, 0}, {0, 0, 0}, {ctx.Self().generation + 1, 1}));
  }
  void Tick(ScriptContext& ctx, float) override {
    const auto objects = ctx.GameObject();
    const auto& p = gPrefabRun;
    CHECK(objects.GetParent(p.placed) == ctx.Self());
    CHECK(objects.GetLocation(p.root) == glm::vec3(3, 5, 7));
    CHECK(objects.GetLocation(p.placed) == glm::vec3(6, 8, 10));
    CHECK(objects.GetRotation(p.placed) == glm::vec3(0, 90, 0));
    CHECK(objects.Exists(p.inactive) && !objects.IsActive(p.inactive));
    CHECK(!objects.Exists(p.missing) && !objects.Exists(p.cancelled) && !objects.Exists(p.badParent) && !objects.Exists(p.notPublished));
  }
};

class PrefabChild final : public ScriptComponent {
public:
  void BeginPlay(ScriptContext& ctx) override {
    CHECK(ctx.GetVariable<int>("Coins") == 25 && ctx.GameObject().CompareTag(ctx.Self(), "Collectible"));
    CHECK(ctx.GameObject().GetLayer(ctx.Self()) == 5);
    CHECK(gPrefabRun.published == 3); // All successful publications happened before any BeginPlay.
    ++gPrefabRun.begun;
  }
  void EndPlay(ScriptContext&) override { ++gPrefabRun.ended; }
};

void TestPrefabRuntime() {
  ScriptRegistry registry;
  CHECK(registry.Register<PrefabDriver>("PrefabDriver", "Prefab Driver"));
  CHECK(registry.Register<PrefabChild>("PrefabChild", "Prefab Child"));
  std::vector<std::unique_ptr<TestActorState>> pool;
  ScriptWorld world;
  world.preparePrefab = [&](std::string_view ref, auto position, auto rotation) -> std::optional<PreparedScriptPrefab> {
    if (ref == "Missing.prefab") return {};
    auto& state = *pool.emplace_back(std::make_unique<TestActorState>());
    state.location = position.value_or(glm::vec3(3, 5, 7));
    state.rotation = rotation.value_or(glm::vec3(1, 2, 3));
    state.canMove = ref != "Dynamic.prefab";
    ScriptSettings script;
    script.variables["Coins"] = 25;
    script.components.push_back({"PrefabChild", true, {}});
    return PreparedScriptPrefab{{&state, std::make_unique<TestActor>(state), script, "Chest", {"Collectible", 5, ref != "Inactive.prefab"}},
        [ref] { if (ref == "Throws.prefab") throw std::runtime_error("intentional failure"); ++gPrefabRun.published; }};
  };
  world.despawn = [](const void*) { ++gPrefabRun.despawned; };
  std::vector<ScriptBinding> bindings;
  ScriptSettings script;
  script.components.push_back({"PrefabDriver", true, {}});
  TestActorState driver;
  bindings.push_back({&driver, std::make_unique<TestActor>(driver), script, "driver"});
  ScriptRuntime rt;
  rt.Start(registry, std::move(bindings), {}, {}, std::move(world));
  CHECK(rt.FlushCommands() && gPrefabRun.begun == 0 && gPrefabRun.published == 3 && gPrefabRun.despawned == 0);
  rt.Tick(0.01f);
  CHECK(gPrefabRun.begun == 2);
  rt.Stop();
  CHECK(gPrefabRun.ended == 2 && gPrefabRun.despawned == 3);
}

struct PlayTreeChecks {
  GameObjectId root, second, failed, incompatible, invalid, cancelled;
  std::string failedKey;
  int prepared = 0, published = 0, started = 0, removed = 0;
} gPlayTree;

class PlayTreeDriver final : public ScriptBehaviour {
public:
  void OnStart(ScriptContext& ctx) override {
    auto& run = gPlayTree;
    run.root = ctx.Instantiate("Tree.prefab", {8, 0, 0}, {0, 90, 0}, ctx.Self());
    run.second = ctx.Instantiate("Tree.prefab", {8, 0, 0}, {0, 90, 0}, ctx.Self());
    run.failed = ctx.Instantiate("Throws.prefab", {}, {}, ctx.Self());
    run.incompatible = ctx.Instantiate("Dynamic.prefab");
    run.invalid = ctx.Instantiate("BadTree.prefab");
    run.cancelled = ctx.Instantiate("Cancelled.prefab");
    CHECK(run.root && run.failed && run.incompatible && run.invalid && run.cancelled);
    CHECK(!ctx.Exists(run.root) && ctx.GameObject().Destroy(run.cancelled));
  }
  void OnUpdate(ScriptContext& ctx, float) override {
    const auto objects = ctx.GameObject();
    const auto& run = gPlayTree;
    const std::vector<GameObjectId> expected{run.root, run.second};
    CHECK(objects.GetChildren(ctx.Self()) == expected);
    CHECK(!objects.Resolve(GameObjectReference{run.failedKey}));
    CHECK(!ctx.Exists(run.failed) && !ctx.Exists(run.incompatible) && !ctx.Exists(run.invalid) && !ctx.Exists(run.cancelled));
    CHECK(objects.FindGameObjects("TreeChild").size() == 2);
  }
};

class PlayTreeMember final : public ScriptBehaviour {
public:
  void OnAwake(ScriptContext& ctx) override {
    const auto objects = ctx.GameObject();
    const auto parent = objects.GetParent(ctx.Self());
    const auto children = objects.GetChildren(ctx.Self());
    CHECK(gPlayTree.published == 2 && ctx.Exists(parent) && children.size() == 1);
    const auto reference = ctx.GetVariable<GameObjectReference>("Child");
    CHECK(reference && objects.Resolve(*reference) == children.front());
    if (ctx.Self() == gPlayTree.root || ctx.Self() == gPlayTree.second) {
      CHECK(objects.GetLocation(ctx.Self()) == glm::vec3(8, 0, 0));
      CHECK(objects.GetGameObjectName(children.front()) == "TreeChild");
    } else {
      CHECK((parent == gPlayTree.root || parent == gPlayTree.second) && objects.GetGameObjectName(children.front()) == "TreeLeaf");
      CHECK(!objects.IsActive(children.front()));
      const auto at = objects.GetLocation(children.front());
      CHECK(at && Near(*at, {8, 3, 0}));
    }
    ++gPlayTree.started;
  }
};

void TestPlayPrefabTree() {
  ScriptRegistry registry;
  CHECK(registry.Register<PlayTreeDriver>("TreeDriver", "Tree Driver"));
  CHECK(registry.Register<PlayTreeMember>("TreeMember", "Tree Member"));
  std::vector<std::unique_ptr<TestActorState>> pool;
  ScriptWorld world;
  world.preparePrefab = [&](std::string_view ref, auto position, auto rotation) -> std::optional<PreparedScriptPrefab> {
    ++gPlayTree.prepared;
    CHECK(ref != "Cancelled.prefab");
    const std::array keys{scene_object_ids::New(), scene_object_ids::New(), scene_object_ids::New()};
    if (ref == "Throws.prefab") gPlayTree.failedKey = keys[2];
    auto make = [&](std::string name, glm::vec3 worldPosition, std::optional<std::size_t> parent, bool active) -> ScriptBinding {
      auto& state = *pool.emplace_back(std::make_unique<TestActorState>());
      state.location = worldPosition;
      state.rotation = rotation.value_or(glm::vec3(0));
      state.canMove = !(ref == "Dynamic.prefab" && name == "TreeLeaf");
      ScriptSettings script;
      script.components.push_back({"TreeMember", true, {}});
      const auto i = name == "TreeRoot" ? 0u : (name == "TreeChild" ? 1u : 2u);
      if (i < 2) script.variables["Child"] = GameObjectReference{keys[i + 1]};
      return {&state, std::make_unique<TestActor>(state), std::move(script), std::move(name), {{}, 0, active}, parent, keys[i]};
    };
    const auto root = position.value_or(glm::vec3(0));
    PreparedScriptPrefab result{make("TreeRoot", root, {}, true), [ref] {
      if (ref == "Throws.prefab") throw std::runtime_error("intentional subtree publication failure");
      ++gPlayTree.published;
    }};
    result.descendants.push_back(make("TreeChild", root + glm::vec3(0, 1, 0), 0, true));
    result.descendants.push_back(make("TreeLeaf", root + glm::vec3(0, 3, 0), ref == "BadTree.prefab" ? 2 : 1, false));
    return result;
  };
  world.despawn = [](const void*) { ++gPlayTree.removed; };
  TestActorState driver;
  ScriptSettings script;
  script.components.push_back({"TreeDriver", true, {}});
  std::vector<ScriptBinding> bindings;
  bindings.push_back({&driver, std::make_unique<TestActor>(driver), std::move(script), "Driver"});
  ScriptRuntime rt;
  rt.Start(registry, std::move(bindings), {}, {}, std::move(world));
  CHECK(rt.FlushCommands() && gPlayTree.prepared == 5 && gPlayTree.published == 2 && gPlayTree.started == 0);
  rt.Tick(.01f);
  CHECK(gPlayTree.started == 4);
  rt.Stop();
  CHECK(gPlayTree.removed == 6);
}

class EventDriver final : public ScriptBehaviour {
public:
  void OnStart(ScriptContext& ctx) override {
    const auto target = ctx.GameObject().FindGameObject("receiver");
    CHECK(ctx.Events().Send(target, "Direct", 25));
    CHECK(ctx.Events().SendToTag("Receiver", "Broadcast", std::string("hello")));
    CHECK(ctx.Events().Emit("Loop"));
    CHECK(!ctx.Events().Send({}, "Direct") && !ctx.Events().Emit("Invalid Name"));
    CHECK(!ctx.Events().Emit("InvalidValue", std::numeric_limits<float>::infinity()));
  }
};
class EventReceiver final : public ScriptBehaviour {
public:
  void OnStart(ScriptContext& ctx) override {
    CHECK(ctx.Events().Subscribe("Broadcast") && ctx.Events().Subscribe("Loop"));
  }
  void OnEvent(ScriptContext& ctx, const ScriptEvent& event) override {
    CHECK(ctx.Exists(event.sender));
    if (event.name == "Direct") {
      CHECK(event.GetValue<int>() == 25 && !event.GetValue<float>());
      ctx.Audio().Emit("direct");
    } else if (event.name == "Broadcast") {
      CHECK(event.GetValue<std::string>() == "hello");
      ctx.Audio().Emit("tag");
      CHECK(ctx.Events().Unsubscribe("Broadcast"));
    } else if (event.name == "Loop") {
      CHECK(!event.GetValue<int>());
      ctx.Audio().Emit("loop");
      ctx.Events().Emit("Loop");
    } else CHECK(false);
  }
};
class DemoEventObserver final : public ScriptBehaviour {
public:
  void OnStart(ScriptContext& ctx) override { CHECK(ctx.Events().Subscribe("ActorDied")); }
  void OnEvent(ScriptContext& ctx, const ScriptEvent& event) override {
    CHECK(event.name == "ActorDied" && ctx.Exists(event.sender));
    CHECK(ctx.GameObject().GetVariable<int>(event.sender, "Health") == 0);
    ctx.Audio().Emit("death-confirmed");
  }
};

void TestGameplayEvents() {
  ScriptRegistry registry;
  CHECK(registry.Register<EventDriver>("Sender", "Sender"));
  CHECK(registry.Register<EventReceiver>("Receiver", "Receiver"));
  TestActorState main, recv, inactive;
  ScriptSettings sender, receiver;
  sender.components.push_back({"Sender", true, {}});
  receiver.components.push_back({"Receiver", true, {}});
  std::vector<ScriptBinding> bindings;
  bindings.push_back({&main, std::make_unique<TestActor>(main), sender, "sender"});
  bindings.push_back({&recv, std::make_unique<TestActor>(recv), receiver, "receiver", {"Receiver"}});
  bindings.push_back({&inactive, std::make_unique<TestActor>(inactive), receiver, "inactive", {"Receiver", 0, false}});
  ScriptRuntime runtime;
  runtime.Start(registry, std::move(bindings));
  CHECK(recv.events.empty());
  runtime.DispatchEvents();
  CHECK((recv.events == std::vector<std::string>{"direct", "tag", "loop"}));
  for (int i = 0; i < 32; ++i) runtime.DispatchEvents();
  CHECK(std::count(recv.events.begin(), recv.events.end(), "loop") == 16 && inactive.events.empty());
  runtime.Stop();
  runtime.DispatchEvents();
  CHECK(inactive.events.empty());
}

GameObjectId worldOther, worldSpawn, failedSpawn;
unsigned fixedPresses = 0, contactsSeen = 0, ended = 0;
class WorldProbe final : public ScriptComponent {
public:
  void BeginPlay(ScriptContext& api) override {
    CHECK(api.Exists(api.Self()));
    worldOther = api.FindGameObject("target");
    CHECK(api.GetVariable<int>(worldOther, "Health") == 10);
    CHECK(api.SetVariable(worldOther, "Health", 7));
    CHECK(api.GetVariable<int>(worldOther, "Health") == 7);
    CHECK(api.Translate({1,0,0}));
    CHECK(api.SetActorScale(2));
    CHECK(api.GetProperty<float>("Speed") == 5); // Out-of-range serialized override falls back to default.
    CHECK(!api.SetProperty("Speed", 12.0f));
    CHECK(api.SetProperty("Speed", 8.0f));
    worldSpawn = api.Spawn("model", {0,0,0});
    CHECK(worldSpawn && !api.Exists(worldSpawn));
    failedSpawn = api.Spawn("missing");
    CHECK(failedSpawn);
    CHECK(api.Exists(api.Self()));
  }
  void FixedTick(ScriptContext& api, float) override {
    CHECK(!api.Exists(failedSpawn));
    fixedPresses += api.IsKeyPressed(65);
  }
  void Contact(ScriptContext& api, const ScriptContact& event) override {
    ++contactsSeen;
    if (event.entered) { CHECK(api.Destroy(event.other)); CHECK(!api.Exists(event.other)); }
  }
  void EndPlay(ScriptContext&) override { ++ended; }
};

class SpawnProbe final : public ScriptComponent {
public:
  void BeginPlay(ScriptContext& api) override { api.EmitAudioEvent("spawn-begin"); }
  void EndPlay(ScriptContext& api) override { api.EmitAudioEvent("spawn-end"); }
};

void TestWorldApi() {
  ScriptRegistry registry;
  CHECK(registry.Register<SpawnProbe>("SpawnProbe", "Spawn Probe"));
  ScriptPropertyMetadata range;
  range.minimum = 0; range.maximum = 10; range.step = 0.5; range.readOnly = true;
  CHECK(registry.Register<WorldProbe>("WorldProbe", "World Probe", ScriptPropertyList{{Property("Speed", 5.0f, range)}}));
  CHECK(registry.Find("WorldProbe")->metadata.at("Speed").readOnly);
  CHECK(!registry.Register<WorldProbe>("Invalid", "Invalid", ScriptPropertyList{{Property("Speed", 12.0f, range)}}));
  TestActorState main, target, spawned;
  ScriptRuntime runtime;
  std::vector<ScriptBinding> bindings;
  ScriptSettings script; script.components.push_back({"WorldProbe", true, {{"Speed", 50.0f}}});
  ScriptSettings settings; settings.variables.emplace("Health", 10);
  bindings.push_back({&main, std::make_unique<TestActor>(main), script, "main"});
  bindings.push_back({&target, std::make_unique<TestActor>(target), settings, "target"});
  bool hidden = false, removed = false;
  ScriptWorld world;
  world.spawn = [&](std::string_view model, glm::vec3) -> std::optional<ScriptBinding> {
    if (model == "missing") return {};
    CHECK(model == "model");
    ScriptSettings script;
    script.components.push_back({"SpawnProbe", true, {}});
    return ScriptBinding{&spawned, std::make_unique<TestActor>(spawned), std::move(script), "spawn"};
  };
  world.hide = [&](const void* key, bool hide) { CHECK(key == &target); hidden = hide; };
  world.despawn = [&](const void* key) { CHECK(key == &spawned); removed = true; };
  runtime.Start(registry, std::move(bindings), {}, {}, std::move(world));
  CHECK(main.location.x == 1 && main.scale == 2);
  CHECK(!runtime.FindOwner(&spawned));
  runtime.FlushCommands();
  CHECK(runtime.FindOwner(&spawned) == worldSpawn && spawned.events.empty());
  ScriptInputState input; input.pressed.insert(65);
  runtime.SetInput(input); runtime.Tick(.005f);
  CHECK((spawned.events == std::vector<std::string>{"spawn-begin"}));
  input.pressed.clear(); runtime.SetInput(input); runtime.Tick(.04f);
  CHECK(fixedPresses == 1);
  const auto self = runtime.FindOwner(&main);
  runtime.DispatchContacts({{self, worldOther, false}});
  CHECK(contactsSeen == 1 && !hidden);
  runtime.FlushCommands(); CHECK(hidden);
  runtime.DispatchContacts({}); CHECK(contactsSeen == 2);
  runtime.Stop(); CHECK(!hidden && removed && ended == 1 && main.location.x == 0 && main.scale == 1);
  CHECK((spawned.events == std::vector<std::string>{"spawn-begin", "spawn-end"}));
  std::vector<ScriptBinding> next;
  next.push_back({&main, std::make_unique<TestActor>(main), {}, "main"});
  runtime.Start({}, std::move(next)); CHECK(runtime.FindOwner(&main) != self); runtime.Stop();
}

std::vector<std::string> phases;
class ExtendedLifecycle final : public ScriptBehaviour {
  std::optional<GameObjectApi> awakeView;
public:
  ~ExtendedLifecycle() override { phases.emplace_back("destructor"); }
  void OnAwake(ScriptContext& ctx) override {
    phases.emplace_back("awake");
    CHECK(ctx.FindGameObject("Peer"));
    awakeView.emplace(ctx.GameObject());
    if (ctx.GameObject().CompareTag(ctx.Self(), "Broken")) throw std::runtime_error("intentional Awake failure");
  }
  void OnEnable(ScriptContext& ctx) override {
    CHECK(awakeView && !awakeView->Self());
    phases.emplace_back("enable");
    if (ctx.GameObject().CompareTag(ctx.Self(), "DeleteOnEnable")) CHECK(ctx.Destroy(ctx.Self()));
  }
  void OnStart(ScriptContext&) override { phases.emplace_back("start"); }
  void OnFixedUpdate(ScriptContext&, float) override { phases.emplace_back("fixed"); }
  void OnUpdate(ScriptContext&, float) override { phases.emplace_back("tick"); }
  void OnLateUpdate(ScriptContext&, float) override { phases.emplace_back("late"); }
  void OnAnimationEvent(ScriptContext&, const ScriptAnimationEvent&) override { phases.emplace_back("animation"); }
  void OnDisable(ScriptContext&) override { phases.emplace_back("disable"); }
  void OnDestroy(ScriptContext&) override { phases.emplace_back("destroy"); }
};
class LifecycleDriver final : public ScriptBehaviour {
public:
  void OnUpdate(ScriptContext& ctx, float) override {
    auto peer = ctx.FindGameObject("Peer");
    const int tick = ++mTick;
    if (tick == 1) CHECK(ctx.GameObject().SetComponentEnabled(peer, "ExtendedLifecycle", true));
    if (tick == 2) CHECK(ctx.GameObject().SetActive(peer, false));
    if (tick == 3) CHECK(ctx.GameObject().SetActive(peer, true));
    if (tick == 4) {
      CHECK(ctx.GameObject().SetComponentEnabled(peer, "ExtendedLifecycle", false));
      CHECK(ctx.GameObject().SetComponentEnabled(peer, "ExtendedLifecycle", true));
    }
  }
private:
  int mTick = 0;
};

void TestExtendedLifecycle() {
  ScriptRegistry registry;
  CHECK(registry.Register<ExtendedLifecycle>("ExtendedLifecycle", "Lifecycle"));
  CHECK(registry.Register<LifecycleDriver>("LifecycleDriver", "Driver"));
  TestActorState peer, driver, broken, immediate, never;
  std::vector<ScriptBinding> bindings;
  const auto bind = [&](auto& actor, const char* name, const char* tag, const char* klass, bool enabled) {
    ScriptBinding binding{&actor, std::make_unique<TestActor>(actor), {}, name, {tag}};
    binding.settings.components.push_back({klass, enabled, {}});
    bindings.push_back(std::move(binding));
  };
  bind(peer, "Peer", "", "ExtendedLifecycle", false);
  bind(driver, "Driver", "", "LifecycleDriver", true);
  bind(broken, "Broken", "Broken", "ExtendedLifecycle", true);
  bind(immediate, "Immediate", "DeleteOnEnable", "ExtendedLifecycle", true);
  bind(never, "Never", "", "ExtendedLifecycle", false);
  ScriptWorld world;
  world.hide = [](const void*, bool) {};
  world.prepareInitialActors = [] { phases.emplace_back("host-ready"); };
  auto lease = std::shared_ptr<void>(&peer, [](void*) { phases.emplace_back("module"); });
  ScriptRuntime runtime;
  phases.clear();
  runtime.Start(registry, std::move(bindings), {}, std::move(lease), std::move(world));
  CHECK((phases == std::vector<std::string>{"host-ready", "awake", "awake", "enable"}));
  CHECK(runtime.FlushCommands());
  CHECK((phases == std::vector<std::string>{"host-ready", "awake", "awake", "enable", "disable", "destroy", "destructor"}));
  phases.clear();
  runtime.Tick(ScriptFixedStep);
  runtime.DispatchLateUpdate();
  CHECK(phases.empty());
  CHECK(!runtime.FlushCommands());
  runtime.Tick(ScriptFixedStep);
  runtime.DispatchAnimationEvent(runtime.FindOwner(&peer), {});
  runtime.DispatchLateUpdate(); runtime.DispatchLateUpdate();
  CHECK((phases == std::vector<std::string>{"awake", "enable", "start", "fixed", "tick", "animation", "late"}));
  CHECK(runtime.FlushCommands() && phases.back() == "disable");
  phases.clear();
  runtime.Tick(ScriptFixedStep);
  runtime.DispatchLateUpdate();
  CHECK(phases.empty());
  CHECK(runtime.FlushCommands());
  runtime.Tick(ScriptFixedStep);
  runtime.DispatchLateUpdate();
  CHECK((phases == std::vector<std::string>{"enable", "fixed", "tick", "late"}));
  CHECK(!runtime.FlushCommands() && phases.back() == "late");
  phases.clear();
  runtime.Stop(); runtime.Stop();
  CHECK((phases == std::vector<std::string>{"destructor", "disable", "destroy", "destructor", "module"}));
  phases.clear();
}
class LifecycleProbe final : public ScriptComponent {
public:
  ~LifecycleProbe() override { phases.emplace_back("destructor"); }
  void BeginPlay(ScriptContext&) override { phases.emplace_back("begin"); }
  void FixedTick(ScriptContext&, float) override { phases.emplace_back("fixed"); }
  void Tick(ScriptContext& api, float) override {
    phases.emplace_back("tick");
    if (api.GetVariable<bool>("Delete").value_or(false)) CHECK(api.Destroy(api.Self()));
  }
  void Contact(ScriptContext&, const ScriptContact&) override { phases.emplace_back("contact"); }
  void EndPlay(ScriptContext&) override { phases.emplace_back("end"); }
};

void TestLifecycleOrder() {
  ScriptRegistry registry;
  CHECK(registry.Register<LifecycleProbe>("Probe", "Probe"));
  TestActorState actor;
  ScriptWorld world;
  world.hide = [&](const void* key, bool hide) {
    CHECK(key == &actor);
    phases.emplace_back(hide ? "hide" : "restore");
  };
  const auto start = [&](ScriptRuntime& runtime, bool remove) {
    ScriptSettings settings{{{"Delete", remove}}, {{"Probe", true, {}}}};
    std::vector<ScriptBinding> bindings;
    bindings.push_back({&actor, std::make_unique<TestActor>(actor), settings, "actor"});
    auto lease = std::shared_ptr<void>(&actor, [](void*) { phases.emplace_back("module"); });
    runtime.Start(registry, std::move(bindings), {}, std::move(lease), world);
  };
  {
    ScriptRuntime runtime;
    start(runtime, false);
    const auto id = runtime.FindOwner(&actor);
    runtime.Tick(1.0f / 60.0f);
    phases.emplace_back("physics");
    runtime.DispatchContacts({{id, {}, false}});
  }
  CHECK((phases == std::vector<std::string>{"begin", "fixed", "tick", "physics", "contact", "end", "destructor", "module"}));
  phases.clear();
  {
    ScriptRuntime runtime;
    start(runtime, true);
    const auto id = runtime.FindOwner(&actor);
    runtime.Tick(1.0f / 60.0f);
    CHECK(!runtime.FindOwner(&actor));
    runtime.DispatchContacts({{id, {}, false}}); // no more callbacks for the pending deletion
    CHECK(runtime.FlushCommands());
    runtime.Stop();
  }
  CHECK((phases == std::vector<std::string>{"begin", "fixed", "tick", "end", "destructor", "hide", "restore", "module"}));
}

// Build and load real, independent DLLs from project directories, including a space in the path.
class DemoTriggerObserver final : public ScriptBehaviour {
  void OnEvent(ScriptContext& ctx, const ScriptEvent& event) override {
    if (event.name == "EnteredZone" && ctx.Exists(event.sender)) ctx.EmitAudioEvent("trigger-relay-confirmed");
  }
};

struct InputObservation {
  bool fixed, down, pressed, released, pad, focused;
  float axis;
  glm::vec2 axes, scroll;
};
std::vector<InputObservation> inputObserved;
class InputProbe final : public ScriptBehaviour {
public:
  void Observe(ScriptContext& ctx, bool fixed) {
    const auto input = ctx.Input();
    CHECK(!input.IsActionDown("Missing") && !input.IsActionPressed("Move") && input.GetInputAxis("Move") == 0);
    CHECK(input.GetInputAxis2D("Missing") == glm::vec2(0) && !input.IsGamepadConnected(-1) && !input.IsGamepadConnected(32));
    inputObserved.push_back({fixed, input.IsActionDown("Jump"), input.IsActionPressed("Jump"),
        input.IsActionReleased("Jump"), input.IsGamepadConnected(2), input.IsFocused(),
        input.GetInputAxis("Throttle"), input.GetInputAxis2D("Move"), input.GetMouseScrollDelta()});
  }
  void OnUpdate(ScriptContext& ctx, float) override { Observe(ctx, false); }
  void OnFixedUpdate(ScriptContext& ctx, float) override { Observe(ctx, true); }
};

InputCatalog TestInputs() {
  return {
    {"Jump", {InputKind::Action, {{.code=GLFW_KEY_SPACE}, {.device=InputDevice::MouseButton, .code=GLFW_MOUSE_BUTTON_LEFT},
        {.device=InputDevice::GamepadButton, .code=GLFW_GAMEPAD_BUTTON_A, .gamepad=2}}}},
    {"Move", {InputKind::Axis2D, {{.code=GLFW_KEY_D}, {.code=GLFW_KEY_A, .inverted=true},
        {.device=InputDevice::GamepadAxis, .code=GLFW_GAMEPAD_AXIS_LEFT_Y, .gamepad=2, .component=1, .deadzone=0.25f,
         .sensitivity=1.5f, .inverted=true}}}},
    {"Throttle", {InputKind::Axis, {{.device=InputDevice::GamepadAxis, .code=GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER, .gamepad=2, .deadzone=0.25f}}}}
  };
}
void TestInputActions() {
  constexpr float step = 1.0f / 60;
  InputActions actions;
  actions.Start(TestInputs());
  InputDevices devices;
  const auto evaluate = [&](std::span<const DigitalInputChange> changes = {}, bool allowed = true) {
    ScriptInputState state;
    actions.Evaluate(devices, changes, allowed, state);
    return state;
  };
  devices.keys.set(GLFW_KEY_SPACE);
  auto state = evaluate();
  CHECK(state.actionsDown.contains("Jump") && state.actionsPressed.empty());
  devices.mouse.set(GLFW_MOUSE_BUTTON_LEFT);
  devices.keys.reset(GLFW_KEY_SPACE);
  const DigitalInputChange swapBindings[]{{InputDevice::MouseButton, GLFW_MOUSE_BUTTON_LEFT, true},
      {InputDevice::Key, GLFW_KEY_SPACE, false}};
  state = evaluate(swapBindings);
  CHECK(state.actionsDown.contains("Jump") && state.actionsPressed.empty() && state.actionsReleased.empty());
  devices.mouse.reset();
  CHECK(evaluate().actionsReleased.contains("Jump"));
  devices.pads[2].connected = true;
  devices.pads[2].buttons.set(GLFW_GAMEPAD_BUTTON_A);
  CHECK(evaluate().actionsPressed.contains("Jump"));
  devices.pads[2].connected = false;
  CHECK(evaluate().actionsReleased.contains("Jump"));
  devices.pads[2].connected = true;
  devices.pads[2].buttons.reset();
  devices.pads[2].axes[GLFW_GAMEPAD_AXIS_LEFT_Y] = -0.5f;
  devices.pads[2].axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] = 0.2f;
  devices.keys.set(GLFW_KEY_D); devices.keys.set(GLFW_KEY_A);
  CHECK(evaluate().axes2D.at("Move") == glm::vec2(0, 0.5f));
  CHECK(evaluate().axes.at("Throttle") == 0);
  devices.pads[2].axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] = 1;
  devices.keys.reset(GLFW_KEY_A);

  const DigitalInputChange tap[]{{InputDevice::Key, GLFW_KEY_SPACE, true}, {InputDevice::Key, GLFW_KEY_SPACE, false}};
  state = evaluate(tap);
  CHECK(!state.actionsDown.contains("Jump") && state.actionsPressed.contains("Jump") && state.actionsReleased.contains("Jump"));
  CHECK(state.connectedGamepads == 4 && state.axes.at("Throttle") == 1 && state.axes2D.at("Move") == glm::vec2(1, 0.5f));
  state.mouseScrollDelta = {0, 2};
  ScriptRegistry registry;
  CHECK(registry.Register<InputProbe>("InputProbe", "Input"));
  TestActorState actor;
  ScriptRuntime runtime;
  ScriptBinding binding{&actor, std::make_unique<TestActor>(actor), {}, "Input"};
  binding.settings.components.push_back({"InputProbe", true, {}});
  std::vector<ScriptBinding> bindings;
  bindings.push_back(std::move(binding));
  runtime.Start(registry, std::move(bindings));
  inputObserved.clear();
  runtime.SetInput(state); runtime.Tick(step / 2);
  CHECK(inputObserved.size() == 1 && !inputObserved[0].fixed && inputObserved[0].pressed && inputObserved[0].released);
  inputObserved.clear();
  runtime.SetInput(evaluate()); runtime.Tick(step * 2);
  CHECK(inputObserved.size() == 3 && inputObserved[0].fixed && inputObserved[0].pressed && inputObserved[0].released);
  CHECK(inputObserved[0].pad && inputObserved[0].axis == 1 && inputObserved[0].axes == glm::vec2(1, 0.5f));
  CHECK(inputObserved[0].scroll == glm::vec2(0, 2) && inputObserved[1].scroll == glm::vec2(0));
  CHECK(!inputObserved[1].pressed && !inputObserved[1].released && !inputObserved[2].pressed && !inputObserved[2].released);
  // Losing focus/capture discards pending fixed edges, even if the next frame regains focus.
  runtime.SetInput(evaluate(tap));
  CHECK(!evaluate({}, false).connectedGamepads);
  devices.keys.set(GLFW_KEY_SPACE);
  state = evaluate();
  CHECK(state.resetActionEdges && state.actionsDown.contains("Jump") && state.actionsPressed.empty());
  inputObserved.clear();
  runtime.SetInput(state); runtime.Tick(step);
  CHECK(inputObserved.size() == 2 && inputObserved[0].down && !inputObserved[0].pressed && !inputObserved[0].released);
  state = evaluate({}, false); state.focused = false;
  runtime.SetInput(state); runtime.Tick(step);
  CHECK(!inputObserved.back().focused && !inputObserved.back().down && !inputObserved.back().pad);
}

class TimerProbe final : public ScriptBehaviour {
public:
  void OnStart(ScriptContext& ctx) override {
    CHECK(ctx.Time().GetGameTime() == 0 && ctx.Time().GetRealTime() == 0);
    CHECK(ctx.Time().GetTimeScale() == 1 && ctx.Time().GetFixedDeltaTime() == ScriptFixedStep);
    CHECK(!ctx.Time().SetTimeScale(0) && !ctx.Time().SetTimeScale(5));
    CHECK(ctx.Time().SetTimeScale(0.5f));
    auto t = ctx.Timer();
    CHECK(!t.SetTimer("bad name", 1) && !t.SetTimer("Zero", 0) && !t.SetTimer("Inf", std::numeric_limits<float>::infinity()));
    CHECK(!t.GetTimerRemaining("Unknown") && !t.IsTimerRunning("Unknown"));
    CHECK(t.SetTimer("A", 0.125f) && t.SetTimer("B", 0.125f) && t.SetTimer("Repeat", 0.125f, true));
    CHECK(t.SetTimer("Manual", 0.125f) && t.PauseTimer("Manual") && !t.IsTimerRunning("Manual"));
    if (ctx.GameObject().CompareTag(ctx.Self(), "Driver")) CHECK(ctx.Events().Subscribe("Control"));
  }
  void OnCollisionEnter(ScriptContext& ctx, const ScriptCollision& e) override {
    CHECK(e.level && ctx.Events().Emit("Control"));
  }
  void OnFixedUpdate(ScriptContext& ctx, float dt) override {
    CHECK(ctx.Time().GetDeltaTime() == dt && dt == ScriptFixedStep && !ctx.Time().IsGamePaused());
  }
  void OnUpdate(ScriptContext& ctx, float dt) override {
    CHECK(ctx.Time().GetDeltaTime() == dt && ctx.Time().GetUnscaledDeltaTime() * 0.5f == dt);
  }
  void OnEvent(ScriptContext& ctx, const ScriptEvent& e) override {
    CHECK(e.name == "Control");
    CHECK(ctx.Timer().GetTimerElapsed("Manual") == 0 && ctx.Timer().ResumeTimer("Manual"));
    CHECK(ctx.Time().PauseGame());
    CHECK(!ctx.Time().IsGamePaused()); // Time changes only at the next frame boundary.
    ctx.EmitAudioEvent("event");
    CHECK(ctx.GameObject().SetComponentEnabled(ctx.FindGameObject("Peer"), "TimerProbe", false));
    CHECK(ctx.GameObject().SetActive(ctx.FindGameObject("Inactive"), false));
  }
  void OnPausedUpdate(ScriptContext& ctx, float dt) override {
    CHECK(ctx.Time().IsGamePaused() && ctx.Time().GetDeltaTime() == 0 && ctx.Time().GetUnscaledDeltaTime() == dt);
    CHECK(ctx.Time().GetGameTime() == 0.125 && ctx.Time().GetRealTime() == 0.5);
    if (ctx.GameObject().CompareTag(ctx.Self(), "Driver")) CHECK(ctx.Time().ResumeGame());
  }
  void OnTimer(ScriptContext& ctx, std::string_view name) override {
    auto t = ctx.Timer();
    ctx.EmitAudioEvent(name);
    if (name == "A") {
      CHECK(!t.IsTimerRunning("A") && t.GetTimerRemaining("A") == 0 && t.GetTimerElapsed("A") == 0.125f);
      CHECK(t.CancelTimer("B") && !t.GetTimerRemaining("B")); // Cancel an already-due entry.
      CHECK(t.SetTimer("Fresh", 0.125f));
    }
    if (name == "Manual") {
      CHECK(t.ResetTimer("A") && t.IsTimerRunning("A") && t.GetTimerElapsed("A") == 0);
      CHECK(ctx.Destroy(ctx.Self()));
    }
  }
  void OnDestroy(ScriptContext& ctx) override { ctx.EmitAudioEvent("destroy"); }
};

void TestTimers() {
  ScriptRegistry registry;
  CHECK(registry.Register<TimerProbe>("TimerProbe", "Timers"));
  ScriptRuntime runtime;
  TestActorState driver, peer, inactive;
  auto Bind = [](TestActorState& actor, const char* name, const char* tag) -> ScriptBinding {
    ScriptBinding binding{&actor, std::make_unique<TestActor>(actor), {}, name, {tag}};
    binding.settings.components.push_back({"TimerProbe", true, {}});
    return binding;
  };
  std::vector<ScriptBinding> actors;
  actors.push_back(Bind(driver, "Driver", "Driver"));
  actors.push_back(Bind(peer, "Peer", ""));
  actors.push_back(Bind(inactive, "Inactive", ""));
  ScriptWorld world;
  world.hide = [](const void*, bool) {};
  runtime.Start(registry, std::move(actors), {}, {}, std::move(world));
  // Reuse a direct host callback to queue an ordinary gameplay event for the first frame.
  const auto driverId = runtime.FindOwner(&driver);
  runtime.DispatchPhysicsContact({}, driverId, true, false, ScriptContactPhase::Enter, false, {});
  runtime.Tick(0.25f);
  runtime.DispatchEvents();
  runtime.DispatchTimers(); runtime.DispatchTimers();
  CHECK((driver.events == std::vector<std::string>{"event", "A", "Repeat"}));
  CHECK((peer.events == std::vector<std::string>{"A", "Repeat"}) && peer.events == inactive.events);
  runtime.FlushCommands();
  runtime.Tick(0.25f);
  CHECK(runtime.IsPaused());
  runtime.DispatchTimers();
  CHECK(driver.events.size() == 3 && peer.events.size() == 2 && inactive.events.size() == 2);
  runtime.Tick(0.75f); // Three periods are coalesced; Manual destroys Self before Repeat can dispatch.
  CHECK(!runtime.IsPaused());
  runtime.DispatchTimers();
  CHECK((driver.events == std::vector<std::string>{"event", "A", "Repeat", "Fresh", "Manual"}));
  CHECK(peer.events.size() == 2 && inactive.events.size() == 2 && !runtime.FindOwner(&driver));
  CHECK(runtime.FlushCommands() && driver.events.back() == "destroy");
  runtime.Stop();
  CHECK(driver.events.size() == 6 && peer.events.back() == "destroy" && inactive.events.back() == "destroy");
}

class CameraProbe final : public ScriptBehaviour {
public:
  static inline std::optional<CameraApi> expired;
  void OnStart(ScriptContext& ctx) override {
    auto camera = ctx.Camera();
    CHECK(camera.GetActiveCamera() == camera.FindCamera("FreeCam"));
    CHECK(camera.GetVisibilityMask() == AllGameplayLayers);
    const auto orbit = camera.FindCamera("Orbit");
    CHECK(!camera.SetVisibilityMask(CameraId{}, 0) && !camera.SetVisibilityMask({999, 0}, 0));
    CHECK(!camera.SetVisibilityMask({orbit.generation, 999}, 0));
    CHECK(camera.SetVisibilityMask(orbit, LayerBit(31)) && camera.GetVisibilityMask() == AllGameplayLayers);
    CHECK(camera.SetVisibilityMask(0) && camera.GetVisibilityMask() == 0);
    expired = camera;
    CHECK(!camera.FindCamera("Unknown") && !camera.WorldToScreen({0, 0, -1}));
    CHECK(!camera.SetActiveCamera({999, 0}) && !camera.SetCameraFOV(180));
    CHECK(!camera.SetCameraRotation({0, 90}) && !camera.SetCameraTarget({100, 1}));
    CHECK(camera.SetActiveCamera(camera.FindCamera("Orbit")));
    CHECK(camera.GetState()->type == ScriptCameraType::ThirdPerson && camera.GetState()->orthographic);
    CHECK(camera.GetVisibilityMask() == LayerBit(31));
    CHECK(!camera.SetCameraPosition({0, 3, 0}) && !camera.SetCameraFOV(65));
    CHECK(camera.SetCameraTarget(ctx.Self()) && camera.SetCameraDistance(8) && camera.SetCameraOffset({1, 2, 0}));
    CHECK(camera.SetCameraRotation({-360, 20}) && camera.GetCameraRotation() == glm::vec2(0, 20));
    CHECK(camera.GetState()->distance == 8 && camera.GetState()->offset == glm::vec3(1, 2, 0));
    CHECK(camera.SetCameraType(ScriptCameraType::Stationary) && camera.SetCameraPosition({0, 0, 0}));
    CHECK(!camera.SetCameraDistance(5) && camera.GetCameraPosition() == glm::vec3(0));
    CHECK(camera.SetActiveCamera(camera.FindCamera("FreeCam")) && camera.SetCameraFOV(75));
    CHECK(camera.GetCameraFOV() == 75 && camera.GetVisibilityMask() == 0);
  }
  void OnUpdate(ScriptContext& ctx, float) override {
    const auto camera = ctx.Camera();
    CHECK(expired && !expired->GetVisibilityMask() && !expired->SetVisibilityMask(AllGameplayLayers));
    CHECK(camera.GetVisibilityMask() == 0);
    CHECK(camera.WorldToScreen({0, 0, -1}) == glm::vec2(410, 320));
    CHECK(!camera.WorldToScreen({0, 0, 1}));
    const auto ray = camera.ScreenToWorldRay({410, 320});
    CHECK(ray && glm::length(ray->origin - glm::vec3(0, 0, -0.1f)) < 1e-4f &&
          glm::length(ray->direction - glm::vec3(0, 0, -1)) < 1e-4f);
  }
};

void TestAuthoredCameraVisibility() {
  const auto legacy = YAML::Load("{camera-name: Camera, position: [0,0,0], view-azimuth: 0, view-elevation: 0}");
  CHECK(legacy.as<CameraSettings>().csPlayVisibilityMask == AllGameplayLayers);
  CHECK(!YAML::convert<CameraSettings>::encode(CameraSettings{})[YAML::PlayVisibilityMaskKey].IsDefined());
  for (const auto* invalid : {"-1", "4294967296", "null", "[31]", "true", "0.5"}) {
    auto node = YAML::Clone(legacy);
    node[YAML::PlayVisibilityMaskKey] = YAML::Load(invalid);
    CHECK(node.as<CameraSettings>().csPlayVisibilityMask == AllGameplayLayers);
  }
  for (const LayerMask mask : {LayerMask{0}, LayerBit(0) | LayerBit(31), AllGameplayLayers}) {
    CameraSettings s;
    s.csPlayVisibilityMask = mask;
    const auto node = YAML::convert<CameraSettings>::encode(s);
    CHECK(YAML::Load(YAML::Dump(node)).as<CameraSettings>().csPlayVisibilityMask == mask);
    YAML::Emitter writer;
    writer << YAML::BeginMap << YAML::Key << "camera-name" << YAML::Value << s.csCamName
        << YAML::Key << "position" << YAML::Value << YAML::Flow << YAML::BeginSeq << 0 << 0 << 0 << YAML::EndSeq
        << YAML::Key << "view-azimuth" << YAML::Value << 0 << YAML::Key << "view-elevation" << YAML::Value << 0;
    YAML::EmitPlayVisibilityMask(writer, s);
    writer << YAML::EndMap;
    CHECK(writer.good() && YAML::Load(writer.c_str()).as<CameraSettings>().csPlayVisibilityMask == mask);
  }

  auto first = std::make_shared<Camera>(); first->setName("Default");
  auto masked = std::make_shared<Camera>(); masked->setName("Masked");
  const auto before = masked->getCameraSettings();
  auto after = before; after.csPlayVisibilityMask = LayerBit(31);
  AssimpSettingsContainer history(nullptr);
  history.getInstanceEditModeCallbackFunction = [] { return instanceEditMode::move; };
  history.setInstanceEditModeCallbackFunction = [](instanceEditMode) {};
  history.getSelectedInstanceCallbackFunction = [] { return 1; };
  history.setSelectedInstanceCallbackFunction = [](int) {};
  history.applyEditCameraSettings(masked, after, before);
  masked->setCameraSettings(after);
  history.undo(); CHECK(masked->getCameraSettings().csPlayVisibilityMask == AllGameplayLayers);
  history.redo(); CHECK(masked->getCameraSettings().csPlayVisibilityMask == LayerBit(31));

  PlayCameras play;
  play.Start({first, masked}, 0);
  CHECK(play.VisibilityMask() == AllGameplayLayers);
  play.Cycle(1); CHECK(play.VisibilityMask() == LayerBit(31));
  CHECK(play.Apply({.op=detail::CameraOp::VisibilityMask, .visibilityMask=0}, {}));
  CHECK(play.VisibilityMask() == 0 && masked->getCameraSettings().csPlayVisibilityMask == LayerBit(31));
  play.Stop();
  play.Start({masked}, 0); CHECK(play.VisibilityMask() == LayerBit(31));
  auto next = std::make_shared<Camera>();
  after.csPlayVisibilityMask = 0;
  next->setCameraSettings(after);
  PlayCameras prepared;
  prepared.Start({next}, 0);
  play.Replace(std::move(prepared));
  CHECK(play.VisibilityMask() == 0);
}

void TestCameras() {
  auto camera = std::make_shared<Camera>();
  camera->setName("FreeCam");
  auto orbit = std::make_shared<Camera>();
  orbit->setName("Orbit");
  orbit->setCameraType(cameraType::thirdPerson_editMode);
  orbit->setCameraProjection(cameraProjection::orthogonal);
  std::vector<std::shared_ptr<Camera>> authored{camera, orbit};
  PlayCameras play;
  play.Start(authored, 0);
  const auto originalId = play.Id();
  ScriptRegistry registry;
  CHECK(registry.Register<CameraProbe>("CameraProbe", "Camera"));
  ScriptRuntime runtime;
  TestActorState actor;
  auto instance = std::make_shared<AssimpInstance>(std::make_shared<AssimpModel>());
  std::vector<ScriptBinding> bindings;
  ScriptBinding binding{&actor, std::make_unique<TestActor>(actor), {}, "Owner"};
  binding.settings.components.push_back({"CameraProbe", true, {}});
  bindings.push_back(std::move(binding));
  ScriptWorld world;
  world.activeCamera = [&] { return play.Id(); };
  world.findCamera = [&](auto name) { return play.Find(name); };
  world.cameraState = [&] { return play.State(); };
  world.cameraCommand = [&](const auto& command, const void* key) {
    if (command.target) CHECK(key == &actor);
    return play.Apply(command, key ? instance : nullptr);
  };
  world.worldToScreen = [&](auto position) { return play.WorldToScreen(position); };
  world.screenToWorldRay = [&](auto pixel) { return play.ScreenToWorldRay(pixel); };
  runtime.Start(registry, std::move(bindings), {}, {}, std::move(world));
  CHECK(play.Active() != camera && play.Active()->getFOV() == 75 && camera->getFOV() == 90);
  CHECK(orbit->getCameraType() == cameraType::thirdPerson_editMode && orbit->getCameraSettings().csThirdPersonDistance == 15);
  auto projection = glm::perspectiveRH_ZO(glm::radians(75.0f), 800.0f / 600.0f, .1f, 500.0f);
  projection[1][1] *= -1;
  play.Present(projection * play.Active()->getViewMatrix(), {10,20}, {800,600});
  runtime.Tick(ScriptFixedStep);
  CHECK(play.WorldToScreen({0, 1, -3})->y < 320);
  play.Cycle(1); CHECK(play.Id() == play.Find("Orbit") && play.VisibilityMask() == LayerBit(31));
  CHECK(play.Apply({.op=detail::CameraOp::Type, .type=ScriptCameraType::ThirdPerson}, {}));
  play.ResolveTarget({}, [](auto*) { return true; });
  CHECK(play.Active()->getActiveFollowTarget() == instance);
  VkRenderData renderData{};
  instance->setWorldPosition({3, 5, 6});
  play.Active()->updateCamera(renderData, ScriptFixedStep);
  CHECK(glm::length(play.State()->position -
      (glm::vec3(3, 5, 6) + glm::vec3(1, 2, 0) - 8.0f * play.Active()->mViewDirection)) < 1e-4f);
  play.ResolveTarget({}, [](auto*) { return false; });
  CHECK(!play.Active()->getActiveFollowTarget());
  auto ortho = glm::orthoRH_ZO(-8.0f, 8.0f, -6.0f, 6.0f, 0.1f, 500.0f);
  ortho[1][1] *= -1;
  play.Present(ortho, {0,0}, {800,600});
  const auto left = play.ScreenToWorldRay({0, 300}), right = play.ScreenToWorldRay({800, 300});
  CHECK(left && right && left->origin.x < right->origin.x && left->direction == right->direction);
  runtime.Stop(); play.Stop();
  CHECK(!play.Id() && !play.WorldToScreen({0,0,-1}));
  play.Start(authored, 1);
  CHECK(!play.Apply({.op=detail::CameraOp::Activate, .camera=originalId}, {}));
  CHECK(play.State()->type == ScriptCameraType::ThirdPerson && play.State()->distance == 15);
  CHECK(play.VisibilityMask() == AllGameplayLayers);
  CHECK(play.Apply({.op=detail::CameraOp::VisibilityMask, .visibilityMask=0}, {}));
  const auto beforeReplace = play.Id();
  PlayCameras prepared;
  prepared.Start({camera}, 0);
  play.Replace(std::move(prepared));
  CHECK(play.Id().slot == 0 && play.Id().generation != beforeReplace.generation);
  CHECK(!play.Apply({.op=detail::CameraOp::VisibilityMask, .camera=beforeReplace, .visibilityMask=0}, {}));
  CHECK(play.VisibilityMask() == AllGameplayLayers);
  CHECK(!play.Apply({.op=detail::CameraOp::Activate, .camera=beforeReplace}, {}));
  CHECK(!play.WorldToScreen({0, 0, -1}));
}

void TestCameraPresentation() {
  auto a = std::make_shared<Camera>(); a->setName("A"); a->setAzimuth(350); a->setFOV(80);
  auto b = std::make_shared<Camera>(); b->setName("B"); b->setAzimuth(10); b->setFOV(60);
  b->setWorldPosition({10, 0, 0});
  auto ortho = std::make_shared<Camera>(); ortho->setName("Ortho");
  ortho->setCameraProjection(cameraProjection::orthogonal); ortho->setOrthoScale(8);
  auto ortho2 = std::make_shared<Camera>(); ortho2->setName("Ortho2");
  ortho2->setCameraProjection(cameraProjection::orthogonal); ortho2->setOrthoScale(4);
  PlayCameras play;
  play.Start({a, b, nullptr, ortho, ortho2}, 0);
  using Op = detail::CameraOp;
  const auto blend = [&](CameraId id, float duration) {
    return play.Apply({.op=Op::Blend, .camera=id, .value=duration}, {});
  };
  const auto shake = [&](float intensity, float duration) {
    return play.Apply({.op=Op::Shake, .vector={intensity, 0, 0}, .value=duration}, {});
  };
  const auto position = [](const auto& view) { return glm::vec3(glm::inverse(view.view)[3]); };
  const auto closeVec = [](glm::vec3 a, glm::vec3 b) { return glm::length(a - b) < 1e-4f; };
  const auto aid = play.Id(), bid = play.Find("B"), oid = play.Find("Ortho");
  CHECK(closeVec(position(play.ComposeView(0)), {}));
  CHECK(!blend({}, 1) && !blend({aid.generation, 2}, 1) && !blend(oid, 1));
  CHECK(!blend(bid, -1) && !blend(bid, 61) && !blend(bid, std::numeric_limits<float>::quiet_NaN()));
  CHECK(!shake(11, 1) && !shake(1, -1) && !shake(std::numeric_limits<float>::infinity(), 1));
  CHECK(play.Apply({.op=Op::VisibilityMask, .camera=bid, .visibilityMask=LayerBit(31)}, {}));
  CHECK(play.VisibilityMask() == AllGameplayLayers);
  CHECK(blend(bid, 2) && play.Id() == bid && play.State()->position.x == 10);
  CHECK(play.VisibilityMask() == LayerBit(31)); // Discrete destination mask, no interpolation.
  const auto half = play.ComposeView(1);
  CHECK(closeVec(position(half), {5, 0, 0}) && half.fov == 70);
  CHECK(closeVec(glm::vec3(half.view * glm::vec4(0, 0, -1, 0)), {0, 0, -1})); // shortest arc across 0
  CHECK(closeVec(position(play.ComposeView(0)), position(half)));
  auto p = glm::perspectiveRH_ZO(glm::radians(half.fov), 1.0f, .1f, 500.0f);
  p[1][1] *= -1;
  play.Present(p * half.view, {0, 0}, {400, 400});
  const auto projected = play.WorldToScreen({5, 0, -5});
  CHECK(projected && glm::length(*projected - glm::vec2(200)) < 1e-3f);
  const auto ray = play.ScreenToWorldRay({200, 200});
  CHECK(ray && closeVec(ray->origin, {5, 0, -.1f}) && closeVec(ray->direction, {0, 0, -1}));
  CHECK(blend(aid, 2)); // interruption starts from the blended pose, not B
  CHECK(closeVec(position(play.ComposeView(0)), position(half)));
  auto follow = std::make_shared<AssimpInstance>(std::make_shared<AssimpModel>());
  follow->setWorldPosition({20, 0, 0});
  CHECK(play.Apply({.op=Op::Type, .type=ScriptCameraType::ThirdPerson}, {}));
  CHECK(play.Apply({.op=Op::Target, .target={1, 1}}, follow));
  VkRenderData rd{};
  play.ResolveTarget({}, [](auto*) { return true; });
  play.Active()->updateCamera(rd, .5f);
  const auto live = play.State()->position;
  CHECK(closeVec(position(play.ComposeView(1)), glm::mix(position(half), live, .5f)));
  follow->setWorldPosition({30, 0, 0});
  play.Active()->updateCamera(rd, .5f);
  CHECK(closeVec(position(play.ComposeView(1)), play.State()->position));
  CHECK(a->getCameraType() == cameraType::free && a->getWorldPosition() == glm::vec3(0));
  CHECK(blend(oid, 0));
  CHECK(play.ComposeView(0).orthoScale == 8);
  CHECK(blend(play.Find("Ortho2"), 2));
  CHECK(play.ComposeView(1).orthoScale == 6);
  CHECK(shake(2, 1));
  const auto shaken = position(play.ComposeView(0));
  CHECK(glm::length(shaken) > 0 && glm::length(shaken) <= 2 && play.State()->position == glm::vec3(0));
  CHECK(closeVec(position(play.ComposeView(0)), shaken));
  CHECK(closeVec(position(play.ComposeView(1)), {}));
  CHECK(shake(2, 1) && shake(0, 1));
  CHECK(closeVec(position(play.ComposeView(0)), {}));
  CHECK(shake(2, 1));
  play.Cycle(-1);
  CHECK(play.Id() == oid && play.ComposeView(0).orthoScale == 8 && closeVec(position(play.ComposeView(0)), {}));
  CHECK(shake(2, 1) && blend(play.Find("Ortho2"), 2));
  PlayCameras replacement;
  replacement.Start({a}, 0);
  play.Replace(std::move(replacement));
  CHECK(!blend(aid, 0) && !play.WorldToScreen({0, 0, -1}) && closeVec(position(play.ComposeView(0)), {}));
  play.Stop();
  CHECK(!shake(1, 1));
}

class SaveProbe final : public ScriptBehaviour {
public:
  void OnStart(ScriptContext& ctx) override {
    auto save = ctx.SaveData();
    CHECK(save.GetSaveSlots().empty() && !save.Exists("Position"));
    CHECK(!save.Save("..\\escape") && !save.Save("../escape") && !save.Save("COM1"));
    CHECK(!save.Set<double>("Bad", std::numeric_limits<double>::quiet_NaN()));
    CHECK(!save.Set<glm::vec4>("BadVec", {0, 0, 0, std::numeric_limits<float>::infinity()}));
    CHECK(save.Set("Position", glm::vec3(3, 5, 6)) && save.Set("Coins", 250) && save.Set("Visited", true));
    CHECK(save.Set("Ratio", 0.125f) && save.Set("Precise", 0.12345678901234567));
    CHECK(save.Set("UV", glm::vec2(0.125f, -0.25f)) && save.Set("Color", glm::vec4(0.25f, 0.5f, 0.75f, 1)));
    CHECK(save.Set<std::string>("Text", "Gr\xC3\xBCn: null\nline") && save.Set<std::string>("Empty", ""));
    CHECK(save.Save("Slot01") && save.Save("Slot02") && save.Clear());
    CHECK((save.GetSaveSlots() == std::vector<std::string>{"slot01", "slot02"}));
    CHECK(save.Load("SLOT01") && save.Get<glm::vec3>("Position") == glm::vec3(3, 5, 6));
    CHECK(save.Get<int>("Coins") == 250 && !save.Get<double>("Coins") && save.Get<bool>("Visited") == true);
    CHECK(save.Get<float>("Ratio") == 0.125f && save.Get<double>("Precise") == 0.12345678901234567);
    CHECK(save.Get<glm::vec2>("UV") == glm::vec2(0.125f, -0.25f) && save.Get<glm::vec4>("Color") == glm::vec4(0.25f, 0.5f, 0.75f, 1));
    CHECK(save.Get<std::string>("Text") == "Gr\xC3\xBCn: null\nline" && save.Get<std::string>("Empty") == "");
    CHECK(save.Remove("Empty") && !save.Exists("Empty") && save.DeleteSave("Slot02") && !save.Load("Slot02"));
    CHECK(save.Exists("Position"));
  }
  void OnUpdate(ScriptContext& ctx, float) override {
    auto save = ctx.SaveData();
    CHECK(!save.Load("Invalid") && save.Get<int>("Coins") == 250);
    CHECK(save.Set("Coins", 100));
    CHECK(!save.Save("Slot01")); // Test owns the staging name, so existing slot must not be changed.
    CHECK(save.Load("Slot01") && save.Get<int>("Coins") == 250);
  }
};

void TestSaveStore(const std::filesystem::path& project) {
  namespace fs = std::filesystem;
  fs::create_directories(project);
  ScriptRegistry registry;
  CHECK(registry.Register<SaveProbe>("SaveProbe", "Save"));
  ScriptRuntime runtime;
  TestActorState actor;
  ScriptBinding binding{&actor, std::make_unique<TestActor>(actor), {}, "Owner"};
  binding.settings.components.push_back({"SaveProbe", true, {}});
  std::vector<ScriptBinding> bindings;
  bindings.push_back(std::move(binding));
  ScriptWorld world;
  world.projectDirectory = project;
  runtime.Start(registry, std::move(bindings), {}, {}, std::move(world));
  const auto dir = project / "Saves";
  CHECK(fs::is_regular_file(dir / "slot01.save.yml"));
  std::ofstream(dir / "invalid.save.yml") << "save-version: 2\nvalues: {}\n";
  std::ofstream(dir / ("slot01.save.yml." + std::to_string(GetCurrentProcessId()) + ".writing")) << "busy";
  runtime.Tick(ScriptFixedStep);
  runtime.Stop();
  SaveStore reopened;
  reopened.Start(project);
  CHECK(!reopened.Get("Coins") && reopened.Load("slot01") && reopened.Get("Coins") == ScriptSaveValue(250));
  const auto secondProject = project / "Other";
  fs::create_directories(secondProject);
  reopened.Start(secondProject);
  CHECK(reopened.Slots().empty() && !reopened.Load("slot01") && !reopened.Get("Coins"));
  const auto outside = secondProject / "Foreign";
  fs::create_directories(outside);
  const auto linked = secondProject / "Saves";
  if (CreateSymbolicLinkW(linked.c_str(), outside.c_str(), SYMBOLIC_LINK_FLAG_DIRECTORY | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)) {
    CHECK(!reopened.Save("Slot01") && !fs::exists(outside / "slot01.save.yml"));
  }
}

void TestProjectModules(const std::filesystem::path& engineRoot, const std::filesystem::path& testRoot) {
  namespace fs = std::filesystem;
  fs::create_directories(testRoot / "src/scripting");
  fs::create_directories(testRoot / "src/scripting/templates");
  for (const char* file : {"ScriptBuild.targets", "ScriptModuleEntry.cpp", "ScriptModule.h", "ScriptRegistry.h", "ScriptComponent.h",
                           "ScriptTypes.h", "ScriptApi.h", "ScriptBehaviour.h", "templates/ScriptTemplate.h", "templates/ScriptTemplate.cpp.in"}) {
    fs::copy_file(engineRoot / "src/scripting" / file, testRoot / "src/scripting" / file);
  }
  fs::create_directories(testRoot / "projects/First Game/Assets/Scripts");
  fs::create_directories(testRoot / "projects/Second Game/Assets/Scripts");
  const auto demoSource = engineRoot / "projects/demo/Assets/Scripts/RotateActor.cpp";
  fs::copy_file(demoSource, testRoot / "projects/First Game/Assets/Scripts/RotateActor.cpp");
  for (const auto* example : {"Healthcheck.cpp", "Healthcheck.h", "EventHealth.cpp", "DamageDealer.cpp", "PrefabSpawner.cpp", "MovingPlatform.cpp", "TriggerRelay.cpp", "ActionJump.cpp", "TimedPrefabSpawner.cpp", "ThirdPersonCamera.cpp", "CameraTransition.cpp", "SavePosition.cpp", "AudioCue.cpp", "AnimationCue.cpp", "BoneMarker.cpp", "SceneSwitch.cpp", "DebugShapeDemo.cpp", "NumericProperties.cpp", "StructuredProperties.cpp", "GameUIDemo.cpp"}) {
    fs::copy_file(demoSource.parent_path() / example, testRoot / "projects/First Game/Assets/Scripts" / example);
  }
  fs::copy_file(demoSource, testRoot / "projects/Second Game/Assets/Scripts/RotateActor.cpp");
  ProjectScripts project(testRoot);
  const auto finishWork = [&] {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(90);
    while (project.IsCompiling() && std::chrono::steady_clock::now() < deadline) {
      project.PumpBuild(true);
      std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    CHECK(!project.IsCompiling());
    return project.State() == BuildState::BuildSuccessful;
  };
  const auto reload = [&] { CHECK(project.Reload()); return finishWork(); };
  const auto build = [&] {
    CHECK(project.Compile());
    CHECK(project.IsCompiling() && !project.Compile());
    CHECK(!project.Reload());
    CHECK(!project.Select("", true));
    return finishWork();
  };
  CHECK((project.Projects() == std::vector<std::string>{"First Game", "Second Game"}));
  CHECK(!project.Select("../demo"));
  CHECK(project.Select("First Game"));
  auto catalog = project.Catalog();
  catalog.tags.insert("Enemy");
  catalog.layers[4] = "NPC";
  CHECK(catalog.collisions.Allows(0, 0) && catalog.collisions.Allows(0, 31));
  CHECK(!catalog.collisions.SetAllowed(0, 32, false));
  CHECK(catalog.collisions.SetAllowed(4, 31, false) && catalog.collisions.SetAllowed(4, 4, false));
  CHECK(!catalog.collisions.Allows(31, 4) && catalog.collisions.Allows(31, 31));
  CHECK(project.SaveCatalog(catalog));
  auto invalidCatalog = catalog;
  invalidCatalog.layers[5] = "NPC";
  CHECK(!project.SaveCatalog(invalidCatalog));
  CHECK(project.Select("Second Game") && project.Catalog().tags.empty());
  CHECK(project.Catalog().collisions.Allows(31, 4) && project.Catalog().collisions.Allows(4, 4));
  const auto legacyGameplay = project.Directory() / "Gameplay.settings.yml";
  std::ofstream(legacyGameplay) << "version: 1\ntags: []\nlayers: {}\n";
  CHECK(project.Select("First Game") && project.Catalog().tags.contains("Enemy") && project.Catalog().layers[4] == "NPC");
  CHECK(!project.Catalog().collisions.Allows(31, 4) && !project.Catalog().collisions.Allows(4, 4));
  CHECK(project.Select("Second Game") && project.Catalog().collisions.Allows(31, 4));
  for (const std::string bad : {"null", "[[4, 32]]", "[[4, 31], [31, 4]]", "[[4]]"}) {
    const std::string text = "version: 1\ntags: []\nlayers: {}\ndisabled-layer-collisions: " + bad + "\n";
    std::ofstream(legacyGameplay, std::ios::binary) << text;
    CHECK(project.Select("First Game") && project.Select("Second Game"));
    CHECK(project.Status().find("Gameplay settings were not loaded:") != std::string::npos);
    CHECK(project.Catalog().collisions.Allows(31, 4) && !project.SaveCatalog(catalog));
    std::ifstream original(legacyGameplay, std::ios::binary);
    CHECK(std::string(std::istreambuf_iterator<char>(original), {}) == text);
  }
  fs::remove(legacyGameplay);
  CHECK(project.Select("First Game"));
  CHECK(project.Inputs().empty() && project.SaveInputs(TestInputs()));
  auto badInputs = TestInputs();
  badInputs.at("Jump").bindings[0].code = -1;
  CHECK(!project.SaveInputs(badInputs));
  CHECK(project.Select("Second Game") && project.Inputs().empty());
  const auto badFile = project.Directory() / "Input.settings.yml";
  std::ofstream(badFile) << "version: 2\ninputs: {}\n";
  CHECK(!project.SaveInputs(TestInputs()));
  fs::remove(badFile);
  CHECK(project.Select("First Game") && project.Inputs().size() == 3);
  const auto& inputBind = project.Inputs().at("Move").bindings.back();
  CHECK(inputBind.deadzone == 0.25f && inputBind.sensitivity == 1.5f && inputBind.component == 1 && inputBind.inverted);
  CHECK(project.Registry().Classes().empty() && project.NeedsBuild());
  CHECK(!project.Create("../Escape"));
  const auto solution = project.Directory() / "GameScripts.sln";
  std::ofstream(solution) << "user-owned solution";
  CHECK(!project.GenerateProjectFiles());
  { std::ifstream original(solution); std::string text; std::getline(original, text); CHECK(text == "user-owned solution"); }
  fs::remove(solution);
  CHECK(project.GenerateProjectFiles());
  CHECK(fs::is_regular_file(solution));
  const auto absent = visualstudio::Open({}, solution, {}, 0, {}, std::chrono::milliseconds(300));
  CHECK(absent.status == visualstudio::OpenStatus::Failed && absent.message.find("not found") != std::string::npos);
  const auto toolsOnly = visualstudio::Open({L"MSBuild.exe", {}}, solution, {}, 0, {}, std::chrono::milliseconds(300));
  CHECK(toolsOnly.status == visualstudio::OpenStatus::Failed && toolsOnly.message.find("Build Tools") != std::string::npos);
  CHECK(!reload());
  CHECK(project.Create("Hello"));
  CHECK(fs::is_regular_file(project.SourceDirectory() / "Hello.h"));
  const auto projectFile = project.Directory() / "GameScripts.vcxproj";
  std::ifstream xml(projectFile, std::ios::binary);
  const std::string projectText(std::istreambuf_iterator<char>(xml), {});
  CHECK(projectText.find("Hello.cpp") != std::string::npos && projectText.find("Hello.h") != std::string::npos);
  CHECK(projectText.find("*.cpp") == std::string::npos);
  xml.close();
  const auto filters = project.Directory() / "GameScripts.vcxproj.filters";
  CHECK(fs::is_regular_file(filters));
  CHECK(!fs::exists(project.Directory() / "GameScripts.vcxproj.user"));
  CHECK(project.GenerateDebugProfile(engineRoot / "GameEngine.exe"));
  CHECK(!project.GenerateDebugProfile(engineRoot / "Other.exe"));
  const auto read = [](const fs::path& file) {
    std::ifstream input(file, std::ios::binary);
    CHECK(input.good());
    return std::string(std::istreambuf_iterator<char>(input), {});
  };
  const auto nested = project.SourceDirectory() / L"Gr\u00fcne Welt";
  fs::create_directories(nested);
  std::ofstream(nested / "Hello.cpp") << "// same name in another folder\n";
  CHECK(project.GenerateProjectFiles());
  const auto stableXml = read(projectFile);
  const auto stableFilters = read(filters);
  CHECK(stableFilters.find("UniqueIdentifier") != std::string::npos && stableFilters.find("Hello.cpp") != std::string::npos);
  std::ofstream(project.SourceDirectory() / "A.cpp") << "// sorts ahead of Hello.cpp\n";
  CHECK(project.GenerateProjectFiles());
  const auto item = [](const std::string& xml) {
    const auto start = xml.find("Assets\\Scripts\\Hello.cpp");
    CHECK(start != std::string::npos);
    return xml.substr(start, xml.find("</ClCompile>", start) - start);
  };
  CHECK(item(stableXml) == item(read(projectFile)));
  fs::remove(project.SourceDirectory() / "A.cpp");
  const auto userProps = project.Directory() / "GameScripts.props";
  const std::string propsText = R"(<Project xmlns="http://schemas.microsoft.com/developer/msbuild/2003">
    <ItemDefinitionGroup><ClCompile><PreprocessorDefinitions>FROM_GAME_PROPS=42;%(PreprocessorDefinitions)</PreprocessorDefinitions>
    </ClCompile><Link><AdditionalOptions>/INCREMENTAL:NO %(AdditionalOptions)</AdditionalOptions></Link></ItemDefinitionGroup>
  </Project>)";
  std::ofstream(userProps, std::ios::binary) << propsText;
  std::ofstream(nested / "Hello.cpp", std::ios::app) << "static_assert(FROM_GAME_PROPS == 42);\n";
  CHECK(project.GenerateProjectFiles() && read(filters) == stableFilters && read(userProps) == propsText);
  CHECK(!project.Create("hello")); // Case-insensitive Windows file matching.
  CHECK(build());
  CHECK(!project.NeedsBuild());
  const auto loadedBeforePlay = project.ModuleLease().get();
  CHECK(project.PreparePlay());
  CHECK(finishWork() && project.ModuleLease().get() == loadedBeforePlay);
  CHECK(project.Registry().Find("Hello"));
  CHECK(project.Registry().Find("Healthcheck") && project.Registry().Find("Example.EventHealth") &&
      project.Registry().Find("Example.DamageDealer"));
  CHECK(project.ScriptSource(*project.Registry().Find("Hello")).filename() == "Hello.cpp");
  CHECK(reload());
  CHECK(!project.NeedsBuild());
  {
    // This is the build path Visual Studio users invoke independently of the editor.
    const auto tools = visualstudio::Find();
    CHECK(visualstudio::Build(tools, solution, L"Debug", L"x64", project.BuildLog()) == 0);
    for (const auto* platform : {L"x64", L"Win32"}) {
      for (const auto* configuration : {L"Debug", L"Release"}) {
        if (std::wstring_view(platform) == L"x64" && std::wstring_view(configuration) == L"Debug") continue;
        CHECK(visualstudio::Build(tools, solution, configuration, platform, project.BuildLog()) == 0);
        const auto output = project.Directory() / "Build/Scripts" / platform / configuration;
        CHECK(fs::is_regular_file(output / "GameScripts.dll") && fs::is_regular_file(output / "GameScripts.pdb"));
      }
    }
    CHECK(reload());
    const auto receipt = project.BuildLog().parent_path() / "GameScripts.succeeded";
    const auto oldReceiptTime = fs::last_write_time(receipt);
    const auto revision = project.ModuleRevision();
    CHECK(visualstudio::Build(tools, solution, L"Debug", L"x64", project.BuildLog()) == 0);
    fs::last_write_time(receipt, oldReceiptTime);
    CHECK(reload() && project.ModuleRevision() > revision);
    const auto newProps = project.Directory() / "Directory.Build.props";
    std::ofstream(newProps) << "<Project />";
    CHECK(!reload()); // the new ancestor props file was absent from the receipt
    fs::remove(newProps);
    const auto lockPath = project.Directory() / "Build/Scripts/build.lock";
    const auto lock = CreateFileW(lockPath.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(lock != INVALID_HANDLE_VALUE);
    CHECK(visualstudio::Build(tools, solution, L"Debug", L"x64", project.BuildLog()) != 0);
    CHECK(CloseHandle(lock));
    CHECK(reload()); // the contended external build must not remove the last good receipt
  }
  CHECK(project.Registry().Find("Example.RotateActor"));

  // Drive the actual demo components across the DLL/host boundary, not just a test stub.
  {
    TestActorState actor;
    ScriptSettings config;
    constexpr auto texture = "Textures/GameUI/hud-diamond.png";
    config.components.push_back({"Example.GameUIDemo", true, {{"HudIconTexture", TextureAssetReference{texture}}}});
    game_ui::Document ui(11);
    ui[0].id = "75010000-0000-0000-0000-000000000001"; ui[0].name = "HUD"; ui[0].kind = game_ui::Kind::Canvas;
    ui[1].id = "75010000-0000-0000-0000-000000000011"; ui[1].name = "HudIcon"; ui[1].kind = game_ui::Kind::Image;
    ui[1].parent = ui[0].id;
    ui[2].id = "75010000-0000-0000-0000-000000000003"; ui[2].name = "StaminaBar";
    ui[2].kind = game_ui::Kind::ProgressBar; ui[2].parent = ui[0].id;
    ui[3].id = "75010000-0000-0000-0000-000000000012"; ui[3].name = "ShowStamina";
    ui[3].kind = game_ui::Kind::Checkbox; ui[3].parent = ui[0].id; ui[3].checked = true;
    ui[4].id = "75010000-0000-0000-0000-000000000013"; ui[4].name = "EffectsVolumeLabel";
    ui[4].kind = game_ui::Kind::Text; ui[4].parent = ui[0].id;
    ui[5].id = "75010000-0000-0000-0000-000000000014"; ui[5].name = "EffectsVolume";
    ui[5].kind = game_ui::Kind::Slider; ui[5].parent = ui[0].id; ui[5].maximum = 1;
    ui[6].id = "75010000-0000-0000-0000-000000000005"; ui[6].name = "PauseMenu";
    ui[6].parent = ui[0].id; ui[6].modal = true;
    ui[3].parent = ui[4].parent = ui[5].parent = ui[6].id;
    ui[7].id = "75010000-0000-0000-0000-000000000015"; ui[7].name = "PlayerName";
    ui[7].kind = game_ui::Kind::TextInput; ui[7].parent = ui[6].id;
    ui[8].id = "75010000-0000-0000-0000-000000000004"; ui[8].name = "Score";
    ui[8].kind = game_ui::Kind::Text; ui[8].parent = ui[0].id;
    ui[9].id = "75010000-0000-0000-0000-000000000016"; ui[9].name = "HUDStyle";
    ui[9].kind = game_ui::Kind::Dropdown; ui[9].parent = ui[6].id; ui[9].options = {"HUD Normal", "HUD Compact"};
    ui[10].id = "75010000-0000-0000-0000-000000000017"; ui[10].name = "PauseHelp";
    ui[10].kind = game_ui::Kind::ScrollView; ui[10].parent = ui[6].id; ui[10].contentHeight = 204; ui[10].scrollY = 30;
    actor.effectsVolume = 0.75f;
    CHECK(game_ui::Validate(ui));
    ScriptWorld world; world.ui = &ui;
    world.hasUIImage = [texture](std::string_view key) { return key == texture; };
    game_ui::Focus focus;
    const game_ui::Rect viewport{{0,0},{1280,720}};
    world.focusUI = [&](std::string_view id) { return focus.Select(ui, game_ui::Layout(ui, viewport), viewport, id); };
    world.uiScrollViewport = [&](bool) { return std::optional(viewport); };
    std::vector<ScriptBinding> bindings;
    bindings.push_back({&actor, std::make_unique<TestActor>(actor), config});
    ScriptRuntime rt;
    rt.Start(project.Registry(), std::move(bindings), project.Name(), project.ModuleLease(), world);
    CHECK(ui[1].image == texture && ui[2].visible && ui[3].checked && !ui[6].visible && focus.Target().empty());
    ScriptInputState press; press.pressed.insert(293); // F4 opens and focuses the modal in the real DLL.
    rt.SetInput(std::move(press)); rt.Tick(0.01f);
    CHECK(ui[6].visible && focus.Target() == ui[3].id && ui[3].checked && ui[10].scrollY == 0);
    rt.SetInput({}); rt.Tick(0.01f); // Pause takes effect at the next frame boundary.
    CHECK(rt.IsPaused());
    rt.SampleUIPointer(ui[3].id); rt.DispatchUIEvents();
    CHECK(ui[3].text == "Show stamina (toggle HUD)");
    rt.SampleUIPointer({}); rt.DispatchUIEvents();
    CHECK(ui[3].text == "Show stamina");
    CHECK(rt.QueueUIActivation(ui[3].id)); rt.DispatchUIEvents();
    CHECK(!ui[2].visible && !ui[3].checked);
    CHECK(rt.QueueUIActivation(ui[3].id)); rt.DispatchUIEvents();
    CHECK(ui[2].visible && ui[3].checked);
    CHECK(ui[5].value == 0.75f && ui[4].text == "Effects volume: 75%");
    CHECK(rt.QueueUISliderSample(ui[5].id, 0.25f)); rt.DispatchUIEvents();
    CHECK(actor.effectsVolume == 0.25f && ui[4].text == "Effects volume: 25%");
    using A = ScriptRuntime::UITextAction;
    CHECK(rt.QueueUITextAction(ui[7].id, A::Append, U'M') && rt.QueueUITextAction(ui[7].id, A::Submit));
    rt.DispatchUIEvents();
    CHECK(ui[7].text == "M" && ui[8].text.find("(M)") != std::string::npos);
    CHECK(rt.QueueUIDropdownOption(ui[9].id, 1)); rt.DispatchUIEvents();
    CHECK(ui[9].selectedOption == 1 && ui[8].text == "Score: 0 (M)" && rt.IsPaused());
    CHECK(rt.QueueUIDropdownOption(ui[9].id, 0)); rt.DispatchUIEvents();
    CHECK(ui[9].selectedOption == 0 && ui[8].text.find("F2: Damage") != std::string::npos);
    rt.Stop();
  }
  {
    TestActorState actor, spawned;
    ScriptSettings config;
    config.components.push_back({"Example.PrefabSpawner", true, {{"ModelOverride", ModelAssetReference{"Models/Props/Crate.glb"}}}});
    std::vector<ScriptBinding> bindings;
    bindings.push_back({&actor, std::make_unique<TestActor>(actor), config});
    ScriptWorld world;
    world.spawn = [](auto, auto) -> std::optional<ScriptBinding> { CHECK(false); return {}; };
    world.spawnModelAsset = [&](std::string_view path, glm::vec3 position) -> std::optional<ScriptBinding> {
      CHECK(path == "Models/Props/Crate.glb" && position == glm::vec3(0,0,2));
      return ScriptBinding{&spawned, std::make_unique<TestActor>(spawned), {}, "model instance"};
    };
    ScriptRuntime runtime;
    runtime.Start(project.Registry(), std::move(bindings), project.Name(), project.ModuleLease(), std::move(world));
    ScriptInputState state;
    state.pressed.insert(80);
    runtime.SetInput(std::move(state));
    runtime.Tick(ScriptFixedStep);
    CHECK(!runtime.FindOwner(&spawned));
    CHECK(runtime.FlushCommands() && runtime.FindOwner(&spawned));
    runtime.Stop();
  }
  {
    auto demoRegistry = project.Registry();
    CHECK(demoRegistry.Register<DemoEventObserver>("Test.Observer", "Observer"));
    TestActorState attacker, victim;
    ScriptSettings player, target;
    player.components.push_back({"Example.DamageDealer", true, {}});
    player.components.push_back({"Test.Observer", true, {}});
    player.components.push_back({"Example.PrefabSpawner", true, {{"Prefab", PrefabReference{"Alternate.prefab"}}}});
    target.components.push_back({"Example.EventHealth", true, {}});
    target.variables.emplace("Health", 25);
    std::vector<ScriptBinding> bindings;
    bindings.push_back({&attacker, std::make_unique<TestActor>(attacker), player, "attacker"});
    bindings.push_back({&victim, std::make_unique<TestActor>(victim), target, "victim", {"Target"}});
    ScriptRuntime demo;
    ScriptWorld world;
    TestActorState spawned;
    bool prefabPublished = false;
    world.preparePrefab = [&](std::string_view reference, auto position, auto rotation) -> std::optional<PreparedScriptPrefab> {
      CHECK(reference == "Alternate.prefab" && position == glm::vec3(0, 0, 2) && !rotation);
      spawned.location = *position;
      return PreparedScriptPrefab{{&spawned, std::make_unique<TestActor>(spawned), {}, "Spawned Target"},
                                  [&] { prefabPublished = true; }};
    };
    demo.Start(demoRegistry, std::move(bindings), project.Name(), project.ModuleLease(), std::move(world));
    ScriptInputState gameInput;
    gameInput.pressed.insert(71);
    gameInput.pressed.insert(80);
    demo.SetInput(gameInput);
    demo.Tick(1.0f / 60.0f);
    demo.DispatchEvents();
    CHECK(attacker.events.empty()); // ActorDied emitted during dispatch waits for the next snapshot.
    demo.DispatchEvents();
    CHECK((attacker.events == std::vector<std::string>{"death-confirmed"}));
    CHECK(!prefabPublished && demo.FlushCommands() && prefabPublished && demo.FindOwner(&spawned));
    demo.SetInput({});
    demo.Tick(1.0f / 60.0f);
    demo.Stop();
  }

  {
    auto demoRegistry = project.Registry();
    CHECK(demoRegistry.Register<DemoTriggerObserver>("Test.TriggerObserver", "Trigger Observer"));
    TestActorState trigger, player;
    ScriptSettings relay, observer;
    relay.components.push_back({"Example.TriggerRelay", true, {}});
    observer.components.push_back({"Test.TriggerObserver", true, {}});
    observer.components.push_back({"Example.AudioCue", true, {{"CueAsset", AudioAssetReference{"Audio/Sounds/Fantozzi-SandR3.wav"}}}});
    observer.components.push_back({"Example.AnimationCue", true, {{"Clip", std::string("Walk")}}});
    std::vector<ScriptBinding> bindings;
    bindings.push_back({&trigger, std::make_unique<TestActor>(trigger), relay, "trigger"});
    bindings.push_back({&player, std::make_unique<TestActor>(player), observer, "player", {"Player"}});
    ScriptRuntime runtime;
    runtime.Start(demoRegistry, std::move(bindings), project.Name(), project.ModuleLease());
    runtime.DispatchPhysicsContact(runtime.FindOwner(&trigger), runtime.FindOwner(&player), false, false,
                                   ScriptContactPhase::Enter, true, {});
    runtime.DispatchEvents();
    CHECK((player.events == std::vector<std::string>{"trigger-relay-confirmed"}));
    CHECK(player.audioAsset == "Audio/Sounds/Fantozzi-SandR3.wav" && player.audioPosition == player.location);
    CHECK(player.animationName == "Walk");
    runtime.DispatchAnimationEvent(runtime.FindOwner(&player), {"Footstep", "Walk", 0, 0.5f, 0.5f});
    CHECK(player.events.back() == "footstep");
  }

  {
    ScriptRuntime runtime;
    TestActorState jumper;
    jumper.grounded = true;
    ScriptSettings script;
    script.components.push_back({"Example.ActionJump", true, {}});
    std::vector<ScriptBinding> actors;
    actors.push_back({&jumper, std::make_unique<TestActor>(jumper), std::move(script)});
    runtime.Start(project.Registry(), std::move(actors), project.Name(), project.ModuleLease());
    ScriptInputState state;
    state.actionsPressed.insert("Jump");
    runtime.SetInput(state);
    runtime.Tick(3.0f / 60);
    CHECK(jumper.impulse == glm::vec3(0, 5, 0));
  }

  {
    ScriptRuntime runtime;
    TestActorState emitter, spawned;
    ScriptSettings script;
    script.components.push_back({"Example.TimedPrefabSpawner", true, {{"Interval", 0.125f}}});
    std::vector<ScriptBinding> actors;
    actors.push_back({&emitter, std::make_unique<TestActor>(emitter), std::move(script)});
    ScriptWorld world;
    int requests = 0;
    world.preparePrefab = [&](std::string_view reference, auto position, auto rotation) -> std::optional<PreparedScriptPrefab> {
      CHECK(reference == "Target.prefab" && position == glm::vec3(0, 0, 2) && !rotation);
      ++requests;
      return PreparedScriptPrefab{{&spawned, std::make_unique<TestActor>(spawned), {}, "Spawned"}, [] {}};
    };
    runtime.Start(project.Registry(), std::move(actors), project.Name(), project.ModuleLease(), std::move(world));
    runtime.Tick(0.125f);
    runtime.DispatchTimers();
    CHECK(requests == 0 && runtime.FlushCommands() && requests == 1);
    runtime.Tick(0.125f);
    runtime.DispatchTimers();
    CHECK(!runtime.FlushCommands() && requests == 1);
  }

  {
    ScriptRuntime runtime;
    TestActorState actor;
    auto camera = std::make_shared<Camera>();
    camera->setName("FreeCam");
    PlayCameras play;
    play.Start({camera}, 0);
    auto target = std::make_shared<AssimpInstance>(std::make_shared<AssimpModel>());
    ScriptWorld world;
    world.findCamera = [&](auto name) { return play.Find(name); };
    world.cameraCommand = [&](const auto& command, const void* key) { return play.Apply(command, key == &actor ? target : nullptr); };
    std::vector<ScriptBinding> bindings;
    ScriptBinding binding{&actor, std::make_unique<TestActor>(actor), {}, "Owner"};
    binding.settings.components.push_back({"Example.ThirdPersonCamera", true, {}});
    bindings.push_back(std::move(binding));
    runtime.Start(project.Registry(), std::move(bindings), project.Name(), project.ModuleLease(), std::move(world));
    play.ResolveTarget({}, [](auto*) { return true; });
    CHECK(play.State()->type == ScriptCameraType::ThirdPerson && play.State()->distance == 8);
    CHECK(play.Active()->getActiveFollowTarget() == target && camera->getCameraType() == cameraType::free);
    runtime.Stop();
  }

  {
    auto entry = std::make_shared<Camera>();
    auto destination = std::make_shared<Camera>();
    destination->setName("CinematicCam");
    destination->setWorldPosition({10, 0, 0});
    PlayCameras play;
    play.Start({entry, destination}, 0);
    play.ComposeView(0);
    ScriptRuntime runtime;
    TestActorState actor;
    ScriptWorld world;
    world.findCamera = [&](auto name) { return play.Find(name); };
    world.cameraCommand = [&](const auto& command, const void*) { return play.Apply(command, {}); };
    std::vector<ScriptBinding> bindings;
    ScriptBinding binding{&actor, std::make_unique<TestActor>(actor), {}, "Owner"};
    binding.settings.components.push_back({"Example.CameraTransition", true, {{"VisibleLayer", 31}}});
    bindings.push_back(std::move(binding));
    runtime.Start(project.Registry(), std::move(bindings), project.Name(), project.ModuleLease(), std::move(world));
    CHECK(play.Id() == play.Find("CinematicCam") && play.VisibilityMask() == LayerBit(31));
    const auto atStart = glm::vec3(glm::inverse(play.ComposeView(0).view)[3]);
    CHECK(atStart.x > 0 && atStart.x < .25f); // shake is also dispatched from the DLL
    CHECK(std::abs(glm::inverse(play.ComposeView(.5f).view)[3].x - 5) < 1e-4f);
    runtime.Stop();
  }

  {
    ScriptRuntime runtime;
    TestActorState actor;
    actor.location = {2, 4, 6};
    ScriptWorld world;
    world.projectDirectory = project.Directory();
    std::vector<ScriptBinding> bindings;
    ScriptBinding binding{&actor, std::make_unique<TestActor>(actor), {}, "Owner"};
    binding.settings.components.push_back({"Example.SavePosition", true, {}});
    bindings.push_back(std::move(binding));
    runtime.Start(project.Registry(), std::move(bindings), project.Name(), project.ModuleLease(), std::move(world));
    ScriptInputState state;
    state.actionsPressed.insert("SavePosition");
    runtime.SetInput(state);
    runtime.Tick(ScriptFixedStep);
    CHECK(fs::is_regular_file(project.Directory() / "Saves/demoposition.save.yml"));
    actor.location = {0, 0, 0};
    state.actionsPressed = {"LoadPosition"};
    runtime.SetInput(state);
    runtime.Tick(ScriptFixedStep);
    CHECK(actor.location == glm::vec3(2, 4, 6));
  }

  {
    ScriptRuntime runtime;
    TestActorState actor;
    std::vector<ScriptBinding> bindings;
    ScriptBinding binding{&actor, std::make_unique<TestActor>(actor), {}, "Owner"};
    binding.settings.components.push_back({"Example.SceneSwitch", true, {}});
    bindings.push_back(std::move(binding));
    ScriptWorld world;
    world.hasScene = [](auto name) { return name == "@entry" || name == "SceneCheckpoint"; };
    bool loaded = false;
    world.beginScenePreparation = [&](auto name) -> ScriptScenePreparation {
      CHECK(name == "SceneCheckpoint" && !loaded);
      return [&](std::size_t) -> std::optional<ScriptScenePreparationStep> {
        return ScriptScenePreparationStep{1.0f, PreparedScriptScene{{}, [&] { loaded = true; }}};
      };
    };
    runtime.Start(project.Registry(), std::move(bindings), project.Name(), project.ModuleLease(), std::move(world));
    ScriptInputState state;
    state.pressed.insert(295);
    runtime.SetInput(std::move(state));
    runtime.Tick(ScriptFixedStep);
    CHECK(!loaded && !runtime.FlushSceneChange() && !loaded);
    CHECK(runtime.FlushSceneChange() && loaded);
    runtime.Stop();
  }

  {
    TestActorState actor;
    ScriptSettings settings;
    const glm::vec3 destination(1.75f,0.5f,1.75f);
    actor.location = {0.25f,0.5f,0.25f};
    actor.navSupported = true;
    settings.components.push_back({"Example.DebugShapeDemo", true,
        {{"PreviewNavigation", true}, {"FollowNavigation", true}, {"NavigationDestination", destination},
         {"NavigationAccelerationOverride", 60.0f}, {"NavigationDecelerationOverride", 12.0f}, {"NavigationTurnSpeedOverride", 180.0f}, {"RequireClearNavigation", true}}});
    navigation::GroundNavigation graph;
    CHECK(graph.Rebuild(std::array{LowerFace, UpperFace}, 0));
    ScriptWorld world;
    world.findNavigationPath = [&](glm::vec3 start, glm::vec3 end, float tolerance) {
      CHECK(start == actor.location && end == destination && tolerance == 1);
      return graph.FindPath(start, end, tolerance);
    };
    std::vector<ScriptBinding> inputs;
    inputs.push_back({&actor, std::make_unique<TestActor>(actor), settings});
    ScriptRuntime runtime;
    runtime.Start(project.Registry(), std::move(inputs), project.Name(), project.ModuleLease(), world);
    const auto route = runtime.SampleDebugDraw(1u << static_cast<unsigned>(ScriptDebugCategory::Navigation));
    CHECK(route.lines.size() == 2 && route.depthTested == 2 && route.lines[0].end == glm::vec3(1,0.05f,1));
    CHECK(actor.navOwned && actor.navClearanceChecks == 3);
    runtime.Tick(ScriptFixedStep);
    runtime.StepNavigation(ScriptFixedStep);
    CHECK(std::abs(glm::distance(actor.location, glm::vec3(0.25f,0.5f,0.25f)) - ScriptFixedStep) < 0.0001f);
    CHECK(actor.location.y == 0.5f && std::abs(actor.rotation.y - 3.0f) < 0.0001f);
    const auto batch = runtime.SampleDebugDraw(1u << static_cast<unsigned>(ScriptDebugCategory::Gameplay) |
                                               1u << static_cast<unsigned>(ScriptDebugCategory::Physics));
    CHECK(batch.lines.size() == 71 && batch.depthTested == 3);
    CHECK(batch.labels.size() == 1 && batch.labels[0].text == "Debug Shape Demo");
    float lastStep = 0;
    bool braked = false;
    for (int i = 0; i < 90; ++i) {
      const auto before = actor.location;
      runtime.StepNavigation(ScriptFixedStep);
      const float step = glm::distance(before, actor.location);
      if (step > 0.0001f && step < lastStep - 0.002f && glm::distance(actor.location, destination) < 0.35f) braked = true;
      lastStep = step;
    }
    CHECK(braked && std::abs(glm::distance(actor.location, destination) - 0.05f) < 0.0001f);
    runtime.Stop();
    CHECK(!actor.navOwned && actor.location == glm::vec3(0.25f,0.5f,0.25f));
    CHECK(runtime.SampleDebugDraw(AllScriptDebugCategories).lines.empty());
  }

  {
    TestActorState actor;
    ScriptComponentSettings slot{"Example.NumericProperties", true,
        {{"Offset", glm::vec2(2,3)}, {"Tint", glm::vec4(0.5f)}, {"Duration", 0.25}}};
    ScriptSettings settings;
    settings.components.push_back(std::move(slot));
    std::vector<ScriptBinding> inputs;
    inputs.push_back({&actor, std::make_unique<TestActor>(actor), settings});
    ScriptRuntime runtime;
    runtime.Start(project.Registry(), std::move(inputs), project.Name(), project.ModuleLease());
    auto batch = runtime.SampleDebugDraw(AllScriptDebugCategories);
    CHECK(batch.lines.size() == 3 && batch.lines.front().color == glm::vec3(0.5f));
    CHECK(glm::length(batch.lines.front().start - glm::vec3(1.9f,0,3)) < 0.001f);
    runtime.BeginFrame(0.25f);
    CHECK(runtime.SampleDebugDraw(AllScriptDebugCategories).lines.empty());
  }

  {
    TestActorState actor;
    ScriptSettings settings;
    settings.components.push_back({"Example.StructuredProperties", true,
        {{"Color", ScriptColor{{0.5f,0.25f,0.75f,1}}}, {"Orientation", glm::quat(0,0,1,0)}, {"Mode", ScriptEnum{999}},
         {"Anchor", GameObjectReference{RefKey}}, {"PreviewLighting", true}, {"PreviewAtmosphere", true}, {"PreviewPointLight", true}, {"HideAnchorModel", true}, {"PreviewMaterialTint", true}}});
    TestActorState anchor{.location={5,0,0}};
    std::vector<ScriptBinding> inputs;
    inputs.push_back({&actor, std::make_unique<TestActor>(actor), settings});
    inputs.push_back({&anchor, std::make_unique<TestActor>(anchor), {}, "Renamed anchor", {}, {}, RefKey});
    ScriptRuntime runtime;
    runtime.Start(project.Registry(), std::move(inputs), project.Name(), project.ModuleLease());
    const auto batch = runtime.SampleDebugDraw(AllScriptDebugCategories);
    CHECK(batch.lines.size() == 3 && batch.lines.front().color == glm::vec3(0.5f,0.25f,0.75f));
    CHECK(runtime.EnvironmentOverrides().mainLightColor == glm::vec3(0.5f,0.25f,0.75f));
    CHECK(runtime.EnvironmentOverrides().fogEnabled == true && runtime.EnvironmentOverrides().fogDensity == 0.035f);
    CHECK(runtime.EnvironmentOverrides().fogColor == glm::vec3(0.5f,0.25f,0.75f));
    CHECK(runtime.EnvironmentOverrides().ambientLight == glm::vec3(0.08f,0.12f,0.18f));
    CHECK(actor.modelVisible && !anchor.modelVisible);
    CHECK(actor.materialColor == glm::vec3(1) && anchor.materialColor == glm::vec3(0.5f, 0.25f, 0.75f));
    const auto& lights = runtime.EnvironmentOverrides().pointLights;
    CHECK(lights && lights->size() == 1 && lights->front().position == glm::vec3(5,2,0));
    CHECK(lights->front().color == glm::vec3(0.5f,0.25f,0.75f) && lights->front().range == 6.0f);
    runtime.Stop();
    CHECK(!runtime.EnvironmentOverrides().pointLights);
    CHECK(actor.modelVisible && anchor.modelVisible);
    CHECK(actor.materialColor == glm::vec3(1) && anchor.materialColor == glm::vec3(1));
    CHECK(batch.lines.front().end == glm::vec3(5,0,-2)); // Typed reference plus the default Arrow.
  }

  {
    ScriptRuntime runtime;
    TestActorState actor;
    auto host = std::make_unique<TestActor>(actor);
    host->animated = std::make_shared<AssimpInstance>(MakeHeadlessAnimatedModel(false), glm::vec3(1, 2, 3));
    ScriptSettings settings;
    settings.components.push_back({"Example.BoneMarker", true, {{"BoneName", std::string("Hand")}}});
    std::vector<ScriptBinding> binds;
    binds.push_back({&actor, std::move(host), std::move(settings)});
    runtime.Start(project.Registry(), std::move(binds), project.Name(), project.ModuleLease());
    runtime.Tick(ScriptFixedStep);
    runtime.DispatchLateUpdate();
    const auto batch = runtime.SampleDebugDraw(AllScriptDebugCategories);
    CHECK(batch.labels.size() == 1 && batch.labels.front().text == "Hand");
    CHECK(batch.labels.front().position == glm::vec3(1, 4, 3));
    runtime.Stop();
  }

  ScriptRuntime runtime;
  TestActorState actor;
  const auto bindings = [&] {
    std::vector<ScriptBinding> result;
    ScriptSettings settings;
    settings.components.push_back({"Example.RotateActor", true, {{"DegreesPerSecond", 50.0f}}, "First Game"});
    result.push_back({&actor, std::make_unique<TestActor>(actor), std::move(settings)});
    return result;
  };
  runtime.Start(project.Registry(), bindings(), project.Name(), project.ModuleLease());
  runtime.Tick(0.5f);
  CHECK(actor.rotation.y == 25.0f);
  CHECK(!project.Select("Second Game"));
  CHECK(!reload()); // Active instances hold a module lease.
  runtime.Stop();
  CHECK(actor.rotation.y == 0.0f);

  CHECK(project.Select("Second Game"));
  CHECK(project.Registry().Classes().empty());
  CHECK(build());
  CHECK(!project.Registry().Find("Hello") && project.Registry().Find("Example.RotateActor"));
  runtime.Start(project.Registry(), bindings(), project.Name(), project.ModuleLease());
  runtime.Tick(0.5f);
  CHECK(actor.rotation.y == 0.0f); // Same class ID in a different project must not bind.
  runtime.Stop();

  const auto waitFor = [&](auto condition) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (!condition() && std::chrono::steady_clock::now() < deadline) {
      project.Update(true);
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    CHECK(condition());
  };
  project.SetAutoReload(false);
  project.SetAutoCompile(true);
  const auto header = project.SourceDirectory() / "Watch.hpp";
  std::ofstream(header) << "// first\n";
  waitFor([&] { return project.State() == BuildState::ReloadRequired && !project.IsCompiling(); });
  CHECK(reload());
  CHECK(!project.NeedsBuild());
  const auto originalTime = fs::last_write_time(header);
  std::ofstream(header) << "// other\n"; // Same size and timestamp, different contents.
  fs::last_write_time(header, originalTime);
  waitFor([&] { return project.State() == BuildState::ChangesDetected; });
  CHECK(project.NeedsBuild());
  waitFor([&] { return project.State() == BuildState::ReloadRequired && !project.IsCompiling(); });
  project.SetAutoCompile(false);
  CHECK(reload());
  fs::remove(header);
  waitFor([&] { return project.State() == BuildState::ChangesDetected; });
  CHECK(build() == false && project.State() == BuildState::ReloadRequired);
  project.SetAutoReload(true);
  waitFor([&] { return project.State() == BuildState::BuildSuccessful; });
  const auto api = testRoot / "src/scripting/ScriptTypes.h";
  std::ofstream(api, std::ios::app) << "\n// simulate API edit\n";
  waitFor([&] { return project.State() == BuildState::ChangesDetected; });
  CHECK(build());
  const auto props = project.Directory() / "Directory.Build.props";
  std::ofstream(props) << "<Project />";
  waitFor([&] { return project.State() == BuildState::ChangesDetected; });
  CHECK(build());
  const auto shadow = project.ModuleLease().get();
  const auto log = project.BuildLog();
  const auto dll = log.parent_path() / "GameScripts.dll";
  const auto unchanged = fs::last_write_time(dll);
  std::ofstream(dll, std::ios::binary | std::ios::trunc) << "bad DLL";
  fs::last_write_time(dll, unchanged);
  CHECK(!reload()); // The receipt fingerprint detects the substitution before LoadLibrary.
  CHECK(project.ModuleLease().get() == shadow);
  CHECK(build());
  const auto currentModule = project.ModuleLease().get();
  CHECK(project.Compile());
  project.CancelBuild();
  CHECK(!finishWork() && project.BuildStatus().find("cancelled") != std::string::npos);
  CHECK(project.ModuleLease().get() == currentModule);
  const auto moduleHeader = testRoot / "src/scripting/ScriptModule.h";
  const auto currentHeader = read(moduleHeader);
  auto wrongAbi = currentHeader;
  const auto version = wrongAbi.find("ModuleApiVersion = ");
  CHECK(version != std::string::npos);
  const auto number = version + std::string_view("ModuleApiVersion = ").size();
  wrongAbi.replace(number, wrongAbi.find(';', number) - number, "0");
  std::ofstream(moduleHeader, std::ios::binary) << wrongAbi;
  CHECK(!build() && project.BuildStatus().find("DLL API") != std::string::npos);
  CHECK(project.ModuleLease().get() == currentModule);
  std::ofstream(moduleHeader, std::ios::binary) << currentHeader;
  CHECK(build());

  CHECK(project.Create("Broken"));
  std::ofstream(project.SourceDirectory() / "Broken.cpp", std::ios::app) << "\n#error intentional test build failure\n";
  CHECK(project.NeedsBuild());
  CHECK(!build());
  CHECK(project.Registry().Find("Example.RotateActor") && fs::is_regular_file(project.BuildLog()));
  CHECK(std::any_of(project.Messages().begin(), project.Messages().end(), [](const auto& entry) {
    return entry.severity == BuildSeverity::Error && entry.file.filename() == "Broken.cpp" && entry.line > 0;
  }));
  CHECK(!reload());
  // The old module is usable even after MSBuild failed; it was never replaced.
  CHECK(project.Registry().Find("Example.RotateActor")->create());
  CHECK(project.Select("NotInstalled", true));
  CHECK(!build());
  CHECK(!fs::exists(project.Directory()));
}
} // namespace

int wmain(int argc, wchar_t** argv) {
  CHECK(visualstudio::QuoteArgument(L"/nologo") == L"/nologo");
  CHECK(visualstudio::QuoteArgument(L"C:\\Meine Spiele\\Gr\u00fcne Welt\\GameScripts.sln") == L"\"C:\\Meine Spiele\\Gr\u00fcne Welt\\GameScripts.sln\"");
  CHECK(visualstudio::SameSolution(L"C:/Projekte/Gr\u00fcne Welt/GameScripts.sln", L"C:/Projekte/Gr\u00fcne Welt/GameScripts.sln"));
  CHECK(!visualstudio::SameSolution(L"C:/A/GameScripts.sln", L"C:/B/GameScripts.sln"));
  CHECK(visualstudio::Open({}, L"missing.sln", {}).status == visualstudio::OpenStatus::Failed);
  const auto diagnostic = ParseBuildMessage("  1>Assets/Scripts/Foo.cpp(14,2): error C1000: test", L"C:/Projects/A");
  CHECK(diagnostic.severity == BuildSeverity::Error && diagnostic.line == 14 && diagnostic.file.filename() == "Foo.cpp");
  CHECK(ParseBuildMessage("LINK : warning LNK4099: test", {}).severity == BuildSeverity::Warning);
  TestSceneRoundTrip();
  TestNumericValueCodec();
  TestSceneLightingComposition();
  TestUIScripting();
  TestUITextInput();
  TestUIDropdown();
  TestUIScroll();
  TestInstanceDrawRanges();
  TestStructuredValueCodec();
  {
    ExtendedInstanceSettings entry;
    entry.isModelFile = "model.glb";
    entry.isGameplayAnimationMarkers = {{1, 0.5f, "GameplayStep"}, {0, 0.25f, "Both", true}};
    entry.isAudioAnimationMarkers = {{0, 0.25f, "AudioStep"}};
    const auto encoded = YAML::Load(YAML::Dump(YAML::convert<ExtendedInstanceSettings>::encode(entry)));
    const auto decoded = encoded.as<ExtendedInstanceSettings>();
    CHECK(decoded.isAudioAnimationMarkers.front().event == "AudioStep" && decoded.isGameplayAnimationMarkers.front().name == "GameplayStep");
    CHECK(decoded.isGameplayAnimationMarkers.front().clip == 1 && decoded.isGameplayAnimationMarkers.front().phase == 0.5f);
    CHECK(!encoded["gameplay-animation-markers"][0]["include-mixer"] && !decoded.isGameplayAnimationMarkers[0].includeMixer);
    CHECK(decoded.isGameplayAnimationMarkers.size() == 2 && decoded.isGameplayAnimationMarkers[1].includeMixer);
    YAML::Emitter sceneWriter;
    sceneWriter << YAML::BeginMap << YAML::Key << "model-file" << YAML::Value << entry.isModelFile;
    YAML::EmitGameplayAnimationMarkers(sceneWriter, entry);
    sceneWriter << YAML::EndMap;
    CHECK(sceneWriter.good());
    const auto editorSaved = YAML::Load(sceneWriter.c_str()).as<ExtendedInstanceSettings>();
    CHECK(editorSaved.isGameplayAnimationMarkers.size() == 2);
    CHECK(!editorSaved.isGameplayAnimationMarkers[0].includeMixer && editorSaved.isGameplayAnimationMarkers[1].includeMixer);
  }
  {
    ModelSettings model;
    model.isPhysX.collider = PhysicsCollider::sphere;
    model.BoundingSphereAdjustmentPhysX = {1, 2, 3, 0.25f};
    ModelSettings loaded;
    YAML::decodePhysXModelSettings(YAML::Load(YAML::Dump(YAML::encodePhysXModelSettings(model))), loaded);
    CHECK(loaded.isPhysX.collider == PhysicsCollider::sphere && loaded.BoundingSphereAdjustmentPhysX == model.BoundingSphereAdjustmentPhysX);
    YAML::decodePhysXModelSettings(YAML::Load("body: 2"), loaded);
    CHECK(loaded.isPhysX.collider == PhysicsCollider::capsule);
  }
  TestSceneObjectIds();
  TestHierarchyDragPayload();
  TestAssetReferences();
  TestObjectReferences();
  TestInspectorUndo();
  TestSubtreePoseEdit();
  TestRuntime();
  TestWorldApi();
  TestBorrowedApi();
  TestGroundNavigation();
  {
    navigation::GroundNavigation graph;
    const glm::vec3 a(0,0,-2), b(0,0,2), left(-2,0,0), right(2,1,0);
    const glm::vec3 start(-0.75f,0.65f,0), end(0.75f,0.375f,0);
    const auto height = [](glm::vec3 point) { return std::abs(point.y - std::max(0.0f, point.x * 0.5f)) < 1e-5f; };
    unsigned checks = 0;
    const auto check = [&](glm::vec3 p, glm::vec3 q, double offset) -> std::optional<bool> {
      ++checks;
      CHECK(height(p) && height(q) && std::abs(offset - start.y) < 1e-6);
      CHECK(!(p.x < 0 && q.x > 0) && !(p.x > 0 && q.x < 0));
      return true;
    };
    CHECK(graph.Rebuild(std::array{GroundFace{left,b,a}, GroundFace{right,a,b}}, 30));
    const auto path = graph.FindLocalDetour(start, end, 1, check);
    CHECK(path.size() == 5 && checks == 4 && path[2] == glm::vec3(0,0,0.5f));
    checks = 0;
    CHECK(graph.FindLocalDetour(start, end, 1, [&](auto p, auto q, double offset) -> std::optional<bool> {
      check(p, q, offset);
      if (p.x == 0) return {};
      return true;
    }).empty() && checks == 3);
    CHECK(graph.Rebuild(std::array{GroundFace{left,b,a}, GroundFace{right,a,b}, GroundFace{right,a,b}}, 30));
    checks = 0;
    CHECK(graph.FindLocalDetour(start, end, 1, check).empty() && checks == 0);
  }
  {
    navigation::GroundNavigation graph;
    CHECK(graph.Rebuild(std::array<GroundFace, 1>{GroundFace{{{0,0,0}, {0,0,2}, {2,0,0}}}}, 30));
    int checks = 0;
    const auto abort = [&](glm::vec3, glm::vec3, double) -> std::optional<bool> { ++checks; return {}; };
    CHECK(graph.FindLocalDetour({0.1f,0,0.1f}, {1.8f,0,0.1f}, 1, abort).empty() && checks == 0);
    CHECK(graph.FindLocalDetour({0.1f,0,0.1f}, {0.5f,0,0.1f}, 1, abort).empty() && checks == 1);
  }
  TestNavigationHost();
  TestDebugGeometry();
  TestDebugLabels();
  TestDebugRuntime();
  TestGameplayObjects();
  TestGameplayEvents();
  TestGameplayHierarchy();
  TestAuthoredParents();
  TestPrefabRuntime();
  TestPlayPrefabTree();
  TestPrefabViewportPlacement();
  TestPrefabLinkHistory();
  TestNavigationProfile();
  if (argc >= 3) {
    TestPrefabTree(std::filesystem::absolute(argv[2]) / L"Prefab tree project");
    TestApplyPrefabSettings(std::filesystem::absolute(argv[2]) / L"Apply prefab project");
    TestPrefabAssets(std::filesystem::absolute(argv[2]) / L"Prefab project");
    TestSaveStore(std::filesystem::absolute(argv[2]) / L"Save project");
    const auto demo = std::filesystem::absolute(argv[1]) / "projects/demo";
    const auto fixtureRoot = std::filesystem::absolute(argv[2]);
    TestPlaySceneAssets(fixtureRoot / L"Scene project", demo);
    TestSceneTransitions(fixtureRoot / L"Scene project");
    TestIncrementalScenes();
    TestPersistentScenes();
    TestPersistentTree();
    const auto asset = prefab::Read(demo, "Target.prefab");
    CHECK(asset && prefab::ResolveAsset(demo, asset->settings.isModelFile));
    const auto demoTree = prefab::ReadTree(demo, "VoxelGroup.prefab");
    CHECK(demoTree && demoTree->size() == 3 && demoTree->at(2).parent == 1);
  }
  TestLifecycleOrder();
  TestExtendedLifecycle();
  TestInputActions();
  TestTimers();
  TestAuthoredCameraVisibility();
  TestCameras();
  TestCameraPresentation();
  if (argc == 4 && std::wstring_view(argv[3]) == L"--visual-studio") {
    // Opt-in: deliberately leaves the new or reused IDE window open.
    for (const auto* name : {L"First Gr\u00fcne Welt", L"Second Gr\u00fcne Welt", L"First Gr\u00fcne Welt"}) {
      namespace fs = std::filesystem;
      const auto root = fs::absolute(argv[2]) / name;
      fs::create_directories(root / "Assets/Scripts");
      const auto source = root / L"Assets/Scripts/Gr\u00fcne Datei.cpp";
      const auto solution = root / "GameScripts.sln";
      const auto tools = visualstudio::Find();
      if (!fs::exists(solution)) {
        std::ofstream(source) << "// DTE test\n#error intentional diagnostic for DTE\n";
        visualstudio::Generate(root, fs::weakly_canonical(fs::path(argv[1]) / "src/scripting"), {source});
        CHECK(visualstudio::Build(tools, solution, L"Debug", L"x64", root / "build.log") != 0);
      }
      BuildMessage diagnostic;
      std::ifstream log(root / "build.log", std::ios::binary);
      for (std::string line; std::getline(log, line);) {
        auto message = ParseBuildMessage(visualstudio::DecodeBuildOutput(line), root);
        if (message.severity == BuildSeverity::Error && message.line == 2 &&
            visualstudio::SameSolution(message.file, source)) {
          diagnostic = std::move(message);
          break;
        }
      }
      CHECK(diagnostic.line == 2);
      const auto opened = visualstudio::Open(tools, solution, diagnostic.file, diagnostic.line);
      std::cout << opened.message << '\n';
      CHECK(opened.status == visualstudio::OpenStatus::FileOpened && opened.message.find("did not confirm") == std::string::npos);
    }
    return 0;
  }
  if (argc == 3) TestProjectModules(argv[1], std::filesystem::path(argv[2]) / L"Gr\u00fcne Welt");
  std::cout << "Scripting tests passed\n";
}
