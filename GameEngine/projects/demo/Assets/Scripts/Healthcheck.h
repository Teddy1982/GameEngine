#pragma once

#include "ScriptBehaviour.h"

class Script_Healthcheck final : public scripting::ScriptBehaviour {
public:
  void OnStart(scripting::ScriptContext& context) override;
  void OnUpdate(scripting::ScriptContext& context, float deltaTime) override;
  void OnFixedUpdate(scripting::ScriptContext& context, float deltaTime) override;
  void OnDestroy(scripting::ScriptContext& context) override;

private:
	bool mWarned = false;
};
