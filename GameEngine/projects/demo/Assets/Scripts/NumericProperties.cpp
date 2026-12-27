#include "ScriptBehaviour.h"
#include "ScriptModule.h"

namespace {
class NumericProperties final : public scripting::ScriptBehaviour {
public:
  void OnStart(scripting::ScriptContext& ctx) override {
    const auto offset = ctx.GetProperty<glm::vec2>("Offset").value_or(glm::vec2(0));
    const auto tint = ctx.GetProperty<glm::vec4>("Tint").value_or(glm::vec4(1));
    const auto duration = ctx.GetProperty<double>("Duration").value_or(2.0);
    ctx.Debug().DrawPoint(ctx.GetActorLocation() + glm::vec3(offset.x, 0, offset.y), glm::vec3(tint), static_cast<float>(duration));
  }
};
}
GAMEENGINE_SCRIPT(NumericProperties, NumericProperties, "Example.NumericProperties", "Numeric Properties",
    scripting::ScriptPropertyList{{
        SCRIPT_PROPERTY(glm::vec2, Offset, glm::vec2(1.0f, 0.0f)),
        SCRIPT_PROPERTY(glm::vec4, Tint, glm::vec4(0.25f, 1.0f, 0.5f, 1.0f),
                        (scripting::ScriptPropertyMetadata{.minimum=0.0, .maximum=1.0})),
        SCRIPT_PROPERTY(double, Duration, 2.0, (scripting::ScriptPropertyMetadata{.minimum=0.0, .maximum=600.0}))
    }})
