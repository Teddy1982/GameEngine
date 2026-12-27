#include "ScriptBehaviour.h"
#include "ScriptModule.h"

namespace {
using namespace scripting;
class StructuredProperties final : public ScriptBehaviour {
public:
  void OnStart(ScriptContext& ctx) override {
    const auto color = ctx.GetProperty<ScriptColor>("Color").value_or(ScriptColor{});
    const auto orientation = ctx.GetProperty<glm::quat>("Orientation").value_or(glm::quat(1,0,0,0));
    const auto mode = ctx.GetProperty<ScriptEnum>("Mode").value_or(ScriptEnum{10});
    const auto reference = ctx.GetProperty<GameObjectReference>("Anchor").value_or(GameObjectReference{});
    const auto objects = ctx.GameObject();
    const auto anchor = objects.Resolve(reference);
    const auto at = objects.GetLocation(anchor).value_or(ctx.GetActorLocation());
    if (ctx.GetProperty<bool>("HideAnchorModel").value_or(false) && anchor)
      ctx.Rendering().SetVisible(anchor, false);
    if (ctx.GetProperty<bool>("PreviewMaterialTint").value_or(false))
      ctx.Rendering().SetMaterialColor(anchor ? anchor : ctx.Self(), glm::vec3(color.rgba));
    auto overrides = ctx.Rendering().GetEnvironmentOverrides().value_or(ScriptEnvironmentOverrides{});
    const bool tint = ctx.GetProperty<bool>("PreviewLighting").value_or(false);
    const bool point = ctx.GetProperty<bool>("PreviewPointLight").value_or(false);
    if (tint) overrides.mainLightColor = glm::vec3(color.rgba);
    if (point) overrides.pointLights = std::vector<ScriptPointLight>{
        {.position = at + glm::vec3(0, 2, 0), .color = glm::vec3(color.rgba), .intensity = 1.0f, .range = 6.0f}};
    const bool atmosphere = ctx.GetProperty<bool>("PreviewAtmosphere").value_or(false);
    if (atmosphere) {
      overrides.fogEnabled = true;
      overrides.fogDensity = 0.035f;
      overrides.fogColor = glm::vec3(color.rgba);
      overrides.ambientLight = glm::vec3(0.08f, 0.12f, 0.18f);
    }
    if (tint || point || atmosphere) ctx.Rendering().SetEnvironmentOverrides(overrides);
    const glm::vec3 rgb(color.rgba);
    if (mode.value == 20) ctx.Debug().DrawPoint(at, rgb, 3);
    else ctx.Debug().DrawArrow(at, at + orientation * glm::vec3(0,0,2), rgb, 3);
  }
};
}
GAMEENGINE_SCRIPT(StructuredProperties, StructuredProperties, "Example.StructuredProperties", "Structured Properties",
    scripting::ScriptPropertyList{{
        SCRIPT_PROPERTY(scripting::GameObjectReference, Anchor, scripting::GameObjectReference{}),
        SCRIPT_PROPERTY(bool, PreviewLighting, false),
        SCRIPT_PROPERTY(bool, PreviewAtmosphere, false),
        SCRIPT_PROPERTY(bool, PreviewPointLight, false),
        SCRIPT_PROPERTY(bool, HideAnchorModel, false),
        SCRIPT_PROPERTY(bool, PreviewMaterialTint, false),
        SCRIPT_PROPERTY(scripting::ScriptColor, Color, (scripting::ScriptColor{{0.25f,1,0.5f,1}})),
        SCRIPT_PROPERTY(glm::quat, Orientation, glm::quat(1,0,0,0)),
        SCRIPT_PROPERTY(scripting::ScriptEnum, Mode, (scripting::ScriptEnum{10}),
            (scripting::ScriptPropertyMetadata{.enumLabels={{10,"Arrow"},{20,"Point"}}}))
    }})
