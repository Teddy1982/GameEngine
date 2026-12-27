#include "ScriptBehaviour.h"
#include "ScriptModule.h"

namespace {
class DemoThirdPersonCamera final : public scripting::ScriptBehaviour {
public:
  void OnStart(scripting::ScriptContext& context) override {
    const auto name = context.GetProperty<std::string>("CameraName").value_or("FreeCam");
    auto camera = context.Camera();
    if (!camera.SetActiveCamera(camera.FindCamera(name))) {
      context.Log("The configured gameplay camera is not in this scene.");
      return;
    }
    camera.SetCameraType(scripting::ScriptCameraType::ThirdPerson);
    camera.SetCameraTarget(context.Self());
    camera.SetCameraDistance(8.0f);
    camera.SetCameraOffset({0, 2, 0});
    camera.SetCameraRotation({0, -15.0f});
  }
};
}
GAMEENGINE_SCRIPT(DemoThirdPersonCamera, DemoThirdPersonCamera, "Example.ThirdPersonCamera", "Third Person Camera", {{"CameraName", std::string("FreeCam")}})
