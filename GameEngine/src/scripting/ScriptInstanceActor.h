#pragma once

#include "ScriptRuntime.h"

class AssimpInstance;
class AudioManager;
class PhysXWorld;

namespace scripting {

// Single production bridge for the renderer and headless PhysX tests.
void DispatchScriptPhysicsContacts(PhysXWorld& physics, ScriptRuntime& runtime);

ScriptBinding BindScriptInstance(const std::shared_ptr<AssimpInstance>& instance, AudioManager* audio, PhysXWorld* physics,
                                 std::string name = {});
std::vector<ScriptBinding> BuildScriptBindings(const std::vector<std::shared_ptr<AssimpInstance>>& instances,
                                               AudioManager* audio, PhysXWorld* physics);

} // namespace scripting
