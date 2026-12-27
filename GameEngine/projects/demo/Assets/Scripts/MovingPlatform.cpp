#include "ScriptBehaviour.h"
#include "ScriptModule.h"

#include <cmath>

namespace {
/// Attach to a kinematic simulation body. The movement is relative to its starting pose.
class MovingPlatform final : public scripting::ScriptBehaviour {
public:
  void OnStart(scripting::ScriptContext& context) override {
    mReady = context.Physics().IsKinematic();
    mOrigin = context.Transform().GetPosition();
    if (!mReady) context.Debug().Log("Moving Platform requires an enabled PhysX kinematic simulation collider.");
  }
  void OnFixedUpdate(scripting::ScriptContext& context, float dt) override {
    if (!mReady) return;
    mPhase = std::fmod(mPhase + dt, 6.2831853f);
    context.Physics().MoveKinematic(mOrigin + glm::vec3(2.0f * std::sin(mPhase), 0, 0));
  }
private:
  glm::vec3 mOrigin{0};
  float mPhase = 0;
  bool mReady = false;
};
}
GAMEENGINE_SCRIPT(MovingPlatform, MovingPlatform, "Example.MovingPlatform", "Moving Platform")
