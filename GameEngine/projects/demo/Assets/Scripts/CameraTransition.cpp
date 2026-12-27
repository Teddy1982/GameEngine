#include "ScriptBehaviour.h"
#include "ScriptModule.h"

namespace {
class DemoCameraTransition final : public scripting::ScriptBehaviour {
public:
  void OnStart(scripting::ScriptContext& context) override {
    const auto name = context.GetProperty<std::string>("CameraName").value_or("CinematicCam");
    const auto camera = context.Camera();
    if (!camera.BlendToCamera(camera.FindCamera(name), 1.0f)) {
      context.Debug().LogWarning("Configure a destination camera with the same projection type.");
      return;
    }
    const int layer = context.GetProperty<int>("VisibleLayer").value_or(-1);
    if (layer >= 0 && layer < static_cast<int>(scripting::MaxGameplayLayers))
      camera.SetVisibilityMask(scripting::LayerBit(static_cast<unsigned>(layer)));
    else if (layer != -1)
      context.Debug().LogWarning("VisibleLayer must be -1 (all layers) or 0..31.");
    camera.ShakeCamera(0.2f, 0.35f);
  }
};
}
GAMEENGINE_SCRIPT(DemoCameraTransition, DemoCameraTransition, "Example.CameraTransition", "Camera Transition",
                  {{"CameraName", std::string("CinematicCam")}, {"VisibleLayer", -1}})
