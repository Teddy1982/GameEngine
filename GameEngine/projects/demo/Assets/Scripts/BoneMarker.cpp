#include "ScriptBehaviour.h"
#include "ScriptModule.h"

namespace {
class DemoBoneMarker final : public scripting::ScriptBehaviour {
public:
  void OnLateUpdate(scripting::ScriptContext& context, float) override {
    const auto name = context.GetProperty<std::string>("BoneName").value_or("");
    if (const auto point = context.Animation().GetBonePosition(name)) {
      context.Debug().DrawText(*point, name);
    }
  }
};
}
GAMEENGINE_SCRIPT(DemoBoneMarker, DemoBoneMarker, "Example.BoneMarker", "Bone Marker",
                  {{"BoneName", std::string("RightHand")}})
