#pragma once

#include <filesystem>
#include "ScriptTypes.h"

namespace scripting {
// Game-thread-only service. Storage is independent of scene properties/variables.
class SaveStore {
public:
  void Start(const std::filesystem::path& project);
  void Stop();
  bool Set(std::string_view key, ScriptSaveValue value);
  std::optional<ScriptSaveValue> Get(std::string_view key) const;
  bool Remove(std::string_view key);
  bool Clear();
  bool Save(std::string_view slot) const;
  bool Load(std::string_view slot);
  bool Delete(std::string_view slot) const;
  std::vector<std::string> Slots() const;
private:
  std::optional<std::filesystem::path> Directory(bool create) const;
  std::optional<std::filesystem::path> File(std::string_view slot, bool create) const;
  std::filesystem::path mProject;
  std::map<std::string, ScriptSaveValue, std::less<>> mValues;
};
}
