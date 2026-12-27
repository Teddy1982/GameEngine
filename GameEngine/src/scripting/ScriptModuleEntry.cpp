#include "ScriptModule.h"

namespace scripting::detail {
// Zero-initialized before any script translation unit registers its callback.
static ModuleRegistrar* registrations;

ModuleRegistrar::ModuleRegistrar(ModuleRegistrationFunction callback) noexcept
    : callback(callback), next(registrations) { registrations = this; }
} // namespace scripting::detail

extern "C" __declspec(dllexport) std::uint32_t GameEngineScriptModuleVersion() {
  return scripting::ModuleAbiTag;
}

extern "C" __declspec(dllexport) bool GameEngineRegisterScripts(scripting::ScriptRegistry& registry) {
  for (auto* entry = scripting::detail::registrations; entry; entry = entry->next) {
    if (!entry->callback(registry)) return false;
  }
  return true;
}
