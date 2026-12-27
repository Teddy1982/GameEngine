#pragma once

#include <cstdint>

#include "ScriptRegistry.h"

namespace scripting {

// Native in-process ABI: build with the engine's toolset, architecture,
// runtime library and iterator debug level. Bump when changing this interface.
inline constexpr std::uint32_t ModuleApiVersion = 61;
inline constexpr std::uint32_t ModuleAbiTag = (ModuleApiVersion << 24) | (_MSC_VER << 8) | _ITERATOR_DEBUG_LEVEL;
using ModuleVersionFunction = std::uint32_t (*)();
using ModuleRegistrationFunction = bool (*)(ScriptRegistry&);

namespace detail {
struct ModuleRegistrar {
  explicit ModuleRegistrar(ModuleRegistrationFunction callback) noexcept;
  ModuleRegistrationFunction callback;
  ModuleRegistrar* next;
};
} // namespace detail
} // namespace scripting

// A linked translation unit registers itself. FileStem is a unique identifier within the .cpp.
#define GAMEENGINE_SCRIPT(FileStem, Class, ...) \
  namespace { \
  const scripting::detail::ModuleRegistrar RegisterScript_##FileStem( \
      [](scripting::ScriptRegistry& registry) { \
        registry.SetRegistrationSource(__FILE__); \
        return registry.Register<Class>(__VA_ARGS__); \
      }); \
  }

#define SCRIPT_PROPERTY(Type, Name, Default, ...) \
  scripting::ScriptProperty{#Name, scripting::ScriptValue(std::in_place_type<Type>, Default), __VA_ARGS__}
