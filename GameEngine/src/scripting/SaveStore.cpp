#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <yaml-cpp/yaml.h>
#include <array>
#include <fstream>

#include "SaveStore.h"

namespace fs = std::filesystem;
namespace scripting {
namespace {
constexpr std::size_t MaxEntries = 256, MaxString = 4096, MaxFile = 4096 * 1024;
constexpr std::array Types{"bool", "int", "float", "double", "string", "vec2", "vec3", "vec4"};
static_assert(Types.size() == std::variant_size_v<ScriptSaveValue>);

bool Key(std::string_view name) { return name.size() <= 96 && IsValidName(name); }
std::string CanonicalSlot(std::string_view name) {
  if (name.size() > 64 || !IsValidName(name)) return {};
  std::string slot(name);
  for (auto& ch : slot) if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
  if (slot == "con" || slot == "prn" || slot == "aux" || slot == "nul" ||
      (slot.size() == 4 && (slot.starts_with("com") || slot.starts_with("lpt")) && slot.back() >= '0' && slot.back() <= '9')) return {};
  return slot;
}
bool Ordinary(const fs::path& path, bool directory, bool allowMissing) {
  const auto attrs = GetFileAttributesW(path.c_str());
  if (attrs == INVALID_FILE_ATTRIBUTES) return allowMissing && GetLastError() == ERROR_FILE_NOT_FOUND;
  return !(attrs & FILE_ATTRIBUTE_REPARSE_POINT) && ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) == directory;
}

bool ValidValue(const ScriptSaveValue& value) {
  return std::visit([](const auto& typed) {
    using T = std::decay_t<decltype(typed)>;
    if constexpr (std::is_floating_point_v<T>) return std::isfinite(typed);
    else if constexpr (std::is_same_v<T, std::string>) {
      return typed.size() <= MaxString && (typed.empty() || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
          typed.data(), static_cast<int>(typed.size()), nullptr, 0) > 0);
    } else if constexpr (std::is_same_v<T, glm::vec2> || std::is_same_v<T, glm::vec3> || std::is_same_v<T, glm::vec4>) {
      for (int i = 0; i < T::length(); ++i) if (!std::isfinite(typed[i])) return false;
      return true;
    } else return true;
  }, value);
}
template<class Vec> Vec ReadVector(const YAML::Node& node) {
  if (!node.IsSequence() || node.size() != Vec::length()) throw std::runtime_error("Invalid saved vector");
  Vec v(0);
  for (int i = 0; i < Vec::length(); ++i) v[i] = node[i].as<float>();
  return v;
}
std::optional<ScriptSaveValue> ReadValue(const YAML::Node& node) {
  if (!node.IsMap() || node.size() != 2) return {};
  const auto type = node["type"].as<std::string>();
  const auto value = node["value"];
  if (type == "bool" && value.IsScalar()) return value.as<bool>();
  if (type == "int" && value.IsScalar()) return value.as<int>();
  if (type == "float" && value.IsScalar()) return value.as<float>();
  if (type == "double" && value.IsScalar()) return value.as<double>();
  if (type == "string" && value.IsScalar()) return value.as<std::string>();
  if (type == "vec2") return ReadVector<glm::vec2>(value);
  if (type == "vec3") return ReadVector<glm::vec3>(value);
  if (type == "vec4") return ReadVector<glm::vec4>(value);
  return {};
}
}

void SaveStore::Start(const fs::path& project) {
  Stop();
  try { if (!project.empty() && project.is_absolute() && fs::is_directory(project)) mProject = fs::canonical(project); }
  catch (const fs::filesystem_error&) {}
}
void SaveStore::Stop() { mProject.clear(); mValues.clear(); }

bool SaveStore::Set(std::string_view name, ScriptSaveValue value) {
  if (mProject.empty() || !Key(name) || !ValidValue(value) || (!mValues.contains(name) && mValues.size() >= MaxEntries)) return false;
  mValues.insert_or_assign(std::string(name), std::move(value));
  return true;
}
std::optional<ScriptSaveValue> SaveStore::Get(std::string_view name) const {
  const auto it = mValues.find(name);
  return it == mValues.end() ? std::nullopt : std::optional(it->second);
}
bool SaveStore::Remove(std::string_view name) {
  const auto it = mValues.find(name);
  if (it == mValues.end()) return false;
  mValues.erase(it);
  return true;
}
bool SaveStore::Clear() {
  if (mProject.empty()) return false;
  mValues.clear();
  return true;
}
std::optional<fs::path> SaveStore::Directory(bool create) const {
  if (mProject.empty() || !Ordinary(mProject, true, false)) return {};
  const auto path = mProject / L"Saves";
  if (create && !Ordinary(path, true, false)) {
    if (!CreateDirectoryW(path.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return {};
  }
  return Ordinary(path, true, false) ? std::optional(path) : std::nullopt;
}
std::optional<fs::path> SaveStore::File(std::string_view slot, bool create) const {
  const auto name = CanonicalSlot(slot);
  if (name.empty()) return {};
  const auto directory = Directory(create);
  if (!directory) return {};
  const auto file = *directory / (name + ".save.yml");
  return Ordinary(file, false, create) ? std::optional(file) : std::nullopt;
}
bool SaveStore::Save(std::string_view slot) const {
  const auto target = File(slot, true);
  if (!target) return false;
  try {
    YAML::Node root;
    root["save-version"] = 1;
    YAML::Node values(YAML::NodeType::Map);
    for (const auto& [name, value] : mValues) {
      YAML::Node entry;
      entry["type"] = Types[value.index()];
      std::visit([&](const auto& typed) {
        using T = std::decay_t<decltype(typed)>;
        if constexpr (std::is_same_v<T, glm::vec2> || std::is_same_v<T, glm::vec3> || std::is_same_v<T, glm::vec4>) {
          for (int i = 0; i < T::length(); ++i) entry["value"].push_back(typed[i]);
        } else entry["value"] = typed;
      }, value);
      values[name] = entry;
    }
    root["values"] = values;
    const auto bytes = YAML::Dump(root);
    if (bytes.size() > MaxFile) return false;
    auto temp = *target;
    temp += L"." + std::to_wstring(GetCurrentProcessId()) + L".writing";
    const auto out = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const auto size = static_cast<DWORD>(bytes.size());
    const bool ready = WriteFile(out, bytes.data(), size, &written, nullptr) && size == written && FlushFileBuffers(out);
    CloseHandle(out);
    if (ready && Ordinary(*target, false, true) && MoveFileExW(temp.c_str(), target->c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    DeleteFileW(temp.c_str());
    return false;
  } catch (const std::exception&) { return false; }
}
bool SaveStore::Load(std::string_view slot) {
  const auto file = File(slot, false);
  if (!file) return false;
  try {
    std::ifstream input(*file, std::ios::binary);
    if (!input) return false;
    std::string bytes(MaxFile + 1, '\0');
    input.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!input.eof() || input.bad() || input.gcount() == 0) return false;
    bytes.resize(static_cast<std::size_t>(input.gcount()));
    const auto documents = YAML::LoadAll(bytes);
    if (documents.size() != 1) return false;
    const auto& root = documents.front();
    if (!root.IsMap() || root.size() != 2 || root["save-version"].as<int>(0) != 1) return false;
    const auto data = root["values"];
    if (!data.IsMap() || data.size() > MaxEntries) return false;
    decltype(mValues) loaded;
    for (const auto& entry : data) {
      const auto name = entry.first.as<std::string>();
      auto value = ReadValue(entry.second);
      if (!Key(name) || !value || !ValidValue(*value) || !loaded.emplace(name, std::move(*value)).second) return false;
    }
    mValues.swap(loaded);
    return true;
  } catch (const std::exception&) { return false; }
}
bool SaveStore::Delete(std::string_view slot) const {
  const auto file = File(slot, false);
  return file && DeleteFileW(file->c_str());
}
std::vector<std::string> SaveStore::Slots() const {
  std::vector<std::string> result;
  try {
    const auto directory = Directory(false);
    if (!directory) return result;
    constexpr std::string_view suffix = ".save.yml";
    for (const auto& entry : fs::directory_iterator(*directory)) {
      const auto text = entry.path().filename().u8string();
      const std::string file(text.begin(), text.end());
      if (!file.ends_with(suffix) || !Ordinary(entry.path(), false, false)) continue;
      const auto slot = file.substr(0, file.size() - suffix.size());
      if (!slot.empty() && CanonicalSlot(slot) == slot) result.push_back(slot);
    }
    std::sort(result.begin(), result.end());
  } catch (const std::exception&) { result.clear(); }
  return result;
}
}
