#include "ProjectScripts.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <algorithm>
#include <fstream>
#include <mutex>
#include <atomic>
#include <array>
#include <charconv>
#include <shellapi.h>
#include <optional>
#include <system_error>
#include <stdexcept>
#include <yaml-cpp/yaml.h>

#include "ScriptModule.h"
#include "VisualStudioScripts.h"
#include "../tools/Logger.h"

#pragma comment(lib, "Shell32.lib")

namespace fs = std::filesystem;

namespace scripting {
namespace {

#ifdef _DEBUG
constexpr wchar_t Configuration[] = L"Debug";
#else
constexpr wchar_t Configuration[] = L"Release";
#endif
#ifdef _WIN64
constexpr wchar_t Architecture[] = L"x64";
#else
constexpr wchar_t Architecture[] = L"Win32";
#endif

// Canonical containment also rejects junctions that redirect projects outside the engine tree.
bool SamePath(const fs::path& a, const fs::path& b) {
  return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}

fs::path LocalPath(const fs::path& path) {
  const auto normalized = path.lexically_normal();
  const auto canonical = fs::weakly_canonical(normalized);
  if (!SamePath(canonical, normalized)) {
    throw std::runtime_error("Redirected project paths are not supported.");
  }
  return canonical;
}

struct ScriptBuildLock {
  HANDLE value = INVALID_HANDLE_VALUE;
  explicit ScriptBuildLock(const fs::path& project) {
    const auto directory = LocalPath(project / "Build/Scripts");
    fs::create_directories(directory);
    value = CreateFileW(LocalPath(directory / "build.lock").c_str(), GENERIC_WRITE, 0, nullptr,
                       OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (value == INVALID_HANDLE_VALUE) throw std::runtime_error("The script project is locked by another build or editor.");
  }
  ~ScriptBuildLock() { CloseHandle(value); }
  ScriptBuildLock(const ScriptBuildLock&) = delete;
  ScriptBuildLock& operator=(const ScriptBuildLock&) = delete;
};

std::uint64_t FileFingerprint(const fs::path& file) {
  std::ifstream input(file, std::ios::binary);
  if (!input) throw std::runtime_error("Could not read a script build input/output.");
  std::uint64_t hash = 14695981039346656037ull;
  std::array<char, 16384> bytes;
  while (input.read(bytes.data(), bytes.size()) || input.gcount()) {
    for (std::streamsize i = 0; i < input.gcount(); ++i) hash = (hash ^ static_cast<unsigned char>(bytes[i])) * 1099511628211ull;
  }
  if (!input.eof()) throw std::runtime_error("Could not read a script build input/output.");
  return hash;
}

std::string CheckReceipt(const fs::path& receipt, const fs::path& dll, const fs::path& project,
                  const std::vector<fs::path>& files) {
  std::ifstream input(receipt, std::ios::binary);
  std::string line;
  const auto next = [&] {
    if (!std::getline(input, line)) return false;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    return true;
  };
  if (!next() || line != "GameEngineScripts/3" || !next() ||
      fs::path(std::wstring(Configuration) + L"|" + Architecture).string() != line) return {};
  if (!next() || line.size() != 32 || line.find_first_not_of("0123456789abcdef") != std::string::npos) return {};
  const auto identity = line;
  std::vector<fs::path> expectedInputs{project / "GameScripts.vcxproj"};
  if (fs::is_regular_file(project / "GameScripts.props")) expectedInputs.push_back(project / "GameScripts.props");
  for (auto directory = project; !directory.empty(); directory = directory.parent_path()) {
    for (const auto* name : {"Directory.Build.props", "Directory.Build.targets"}) {
      const auto file = directory / name;
      if (fs::is_regular_file(file)) expectedInputs.push_back(file);
    }
    if (directory == directory.root_path()) break;
  }
  auto expectedSources = files;
  const auto consume = [](auto& paths, const fs::path& file) {
    const auto match = std::ranges::find_if(paths, [&](const auto& path) { return SamePath(path, file); });
    if (match != paths.end()) paths.erase(match);
  };
  bool output = false;
  while (next()) {
    const auto first = line.find('|');
    const auto second = first == std::string::npos ? first : line.find('|', first + 1);
    if (second == std::string::npos || second - first != 17) return {};
    std::uint64_t hash;
    const auto parsed = std::from_chars(line.data() + first + 1, line.data() + second, hash, 16);
    if (parsed.ec != std::errc{} || parsed.ptr != line.data() + second) return {};
    const fs::path file(std::u8string(line.begin() + second + 1, line.end()));
    if (!file.is_absolute() || !fs::is_regular_file(file) || hash != FileFingerprint(file)) return {};
    const auto kind = line.substr(0, first);
    if (kind == "output") {
      if (output || !SamePath(file, dll)) return {};
      output = true;
    } else if (kind == "source") {
      consume(expectedSources, file);
    } else if (kind == "input") {
      consume(expectedInputs, file);
    } else return {};
  }
  return input.eof() && output && expectedInputs.empty() && expectedSources.empty() ? identity : std::string{};
}

bool ProjectName(std::string_view name) {
  return !name.empty() && name.back() != '.' && name.back() != ' ' &&
      name.find_first_of("/\\:\"<>|?*;[]") == std::string_view::npos &&
      std::none_of(name.begin(), name.end(), [](unsigned char ch) { return ch < 32; });
}

std::string ExpandTemplate(const fs::path& path, const std::string& fileName) {
  std::ifstream input(path, std::ios::binary);
  if (!input) throw std::runtime_error("Script template not found under src/scripting/templates.");
  std::string text(std::istreambuf_iterator<char>(input), {});
  const auto replace = [&](std::string_view token, std::string_view value) {
    for (std::size_t offset = 0; (offset = text.find(token, offset)) != std::string::npos; offset += value.size()) {
      text.replace(offset, token.size(), value);
    }
  };
  replace("{{CLASS_NAME}}", "Script_" + fileName);
  replace("{{FILE_NAME}}", fileName);
  return text;
}

bool CreateSource(const fs::path& path, const std::string& text) {
  HANDLE output = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (output == INVALID_HANDLE_VALUE) return false;
  DWORD written = 0;
  const auto length = static_cast<DWORD>(text.size());
  const bool saved = WriteFile(output, text.data(), length, &written, nullptr) && written == length;
  CloseHandle(output);
  if (!saved) DeleteFileW(path.c_str());
  return saved;
}

bool ValidCatalog(const GameplayCatalog& settings) {
  if (settings.layers[0] != "Default" || settings.tags.size() > 256) return false;
  for (const auto& tag : settings.tags) if (tag.empty() || !IsValidTag(tag)) return false;
  std::set<std::string, std::less<>> names;
  for (const auto& name : settings.layers) if (!name.empty() && (!IsValidTag(name) || !names.insert(name).second)) return false;
  return true;
}

GameplayCatalog ReadCatalog(const fs::path& directory) {
  const auto file = LocalPath(directory / "Gameplay.settings.yml");
  if (!fs::exists(file)) return {};
  if (!fs::is_regular_file(file) || fs::file_size(file) > 65536) throw std::runtime_error("Invalid gameplay settings file.");
  std::ifstream input(file, std::ios::binary);
  const auto data = YAML::Load(input);
  if (!data.IsMap() || data["version"].as<int>(0) != 1) throw std::runtime_error("Unknown gameplay settings format.");
  GameplayCatalog result;
  const auto tags = data["tags"];
  const auto layers = data["layers"];
  if (!tags.IsSequence() || !layers.IsMap()) throw std::runtime_error("Invalid gameplay tags or layers.");
  for (const auto& tag : tags) if (!result.tags.insert(tag.as<std::string>()).second) throw std::runtime_error("Duplicate gameplay tag.");
  std::set<unsigned> used;
  for (const auto& row : layers) {
    const auto index = row.first.as<unsigned>();
    if (!index || index >= MaxGameplayLayers || !used.insert(index).second) throw std::runtime_error("Invalid or duplicated layer index.");
    result.layers[index] = row.second.as<std::string>();
  }
  if (const auto disabled = data["disabled-layer-collisions"]) {
    if (!disabled.IsSequence() || disabled.size() > MaxGameplayLayers * (MaxGameplayLayers + 1) / 2)
      throw std::runtime_error("Invalid disabled layer collision list.");
    for (const auto& pair : disabled) {
      if (!pair.IsSequence() || pair.size() != 2) throw std::runtime_error("Expected a pair of gameplay layer slots.");
      const auto a = pair[0].as<unsigned>(), b = pair[1].as<unsigned>();
      if (!result.collisions.Allows(a, b)) throw std::runtime_error("Invalid or duplicated layer collision pair.");
      result.collisions.SetAllowed(a, b, false);
    }
  }
  if (!ValidCatalog(result)) throw std::runtime_error("Invalid gameplay tag or layer name.");
  return result;
}

constexpr auto InputFile = "Input.settings.yml";
constexpr auto MaxInputFileBytes = 512 * 1024;
constexpr std::array InputKinds{"action", "axis", "axis2D"};
constexpr std::array InputDevicesNames{"key", "mouseButton", "gamepadButton", "gamepadAxis"};
template<class Enum, std::size_t N> Enum InputToken(const YAML::Node& node, const std::array<const char*, N>& names) {
  const auto token = node.as<std::string>();
  const auto it = std::find(names.begin(), names.end(), token);
  if (it == names.end()) throw std::runtime_error("Unknown input kind or device.");
  return static_cast<Enum>(it - names.begin());
}
InputCatalog ReadInputs(const fs::path& directory) {
  const auto file = LocalPath(directory / InputFile);
  if (!fs::exists(file)) return {};
  if (!fs::is_regular_file(file) || fs::file_size(file) > MaxInputFileBytes) throw std::runtime_error("Invalid input settings file.");
  std::ifstream input(file, std::ios::binary);
  const auto data = YAML::Load(input);
  if (!data.IsMap() || data["version"].as<int>(0) != 1) throw std::runtime_error("Unknown input settings format.");
  const auto entries = data["inputs"];
  if (!entries.IsMap() || entries.size() > MaxNamedInputs) throw std::runtime_error("Invalid input list.");
  InputCatalog result;
  for (const auto& entry : entries) {
    const auto name = entry.first.as<std::string>();
    const auto row = entry.second;
    if (!row.IsMap()) throw std::runtime_error("Invalid input entry.");
    NamedInput value{InputToken<InputKind>(row["kind"], InputKinds), {}};
    const auto binds = row["bindings"];
    if (!binds.IsSequence() || binds.size() > MaxInputBindings) throw std::runtime_error("Invalid input binding list.");
    for (const auto& bind : binds) {
      if (!bind.IsMap()) throw std::runtime_error("Invalid input binding.");
      InputBinding b;
      b.device = InputToken<InputDevice>(bind["device"], InputDevicesNames);
      b.code = bind["code"].as<int>();
      if (bind["gamepad"]) b.gamepad = bind["gamepad"].as<int>();
      if (bind["component"]) b.component = bind["component"].as<int>();
      if (bind["deadzone"]) b.deadzone = bind["deadzone"].as<float>();
      if (bind["sensitivity"]) b.sensitivity = bind["sensitivity"].as<float>();
      if (bind["inverted"]) b.inverted = bind["inverted"].as<bool>();
      value.bindings.push_back(b);
    }
    if (!result.emplace(name, std::move(value)).second) throw std::runtime_error("Duplicate input name.");
  }
  if (!ValidateInputCatalog(result)) throw std::runtime_error("Invalid input name or binding range.");
  return result;
}

bool ReservedClassName(std::string_view name) {
  std::string upper(name);
  for (auto& ch : upper) if (ch >= 'a' && ch <= 'z') ch -= 'a' - 'A';
  return upper == "CON" || upper == "PRN" || upper == "AUX" || upper == "NUL" ||
      (upper.size() == 4 && (upper.starts_with("COM") || upper.starts_with("LPT")) &&
       upper.back() >= '0' && upper.back() <= '9');
}

} // namespace

const char* BuildStateName(BuildState state) {
  switch (state) {
    case BuildState::Idle: return "Idle";
    case BuildState::ChangesDetected: return "ChangesDetected";
    case BuildState::Compiling: return "Compiling";
    case BuildState::BuildSuccessful: return "BuildSuccessful";
    case BuildState::BuildFailed: return "BuildFailed";
    case BuildState::ReloadRequired: return "ReloadRequired";
  }
  return "Unknown";
}

struct ProjectScripts::Snapshot {
  std::string project, signature, problem;
  unsigned generation = 0;
  std::string receipt;
  bool HasOutput() const { return !receipt.empty(); }
};

struct ProjectScripts::PreparedModule {
  Snapshot snapshot;
  fs::path file, pdb;
  std::unique_ptr<ScriptBuildLock> lock;
  bool compile = false, forceReload = false;
  ~PreparedModule() {
    if (!file.empty()) DeleteFileW(file.c_str());
    if (!pdb.empty()) { DeleteFileW(pdb.c_str()); RemoveDirectoryW(pdb.parent_path().c_str()); }
  }
};

struct ProjectScripts::BuildJob {
  std::mutex mutex;
  std::vector<BuildMessage> pending;
  struct Outcome {
    std::unique_ptr<PreparedModule> artifact;
    std::unique_ptr<Snapshot> unchanged;
    std::string failure, attempted;
    fs::path log;
  };
  std::future<Outcome> result;
  bool cancelled = false; // Engine thread only.
  std::jthread worker; // Joined before other fields are destroyed.
};

ProjectScripts::ProjectScripts(fs::path engineRoot) : mEngineRoot(fs::weakly_canonical(std::move(engineRoot))) {}
ProjectScripts::~ProjectScripts() {
  mBuild.reset();
  mOpenWorker.request_stop();
  Unload();
}

void ProjectScripts::Unload() {
  mRegistry = {};
  mModule.reset();
  mBuilt = false;
  mBuiltSnapshot.clear();
}

std::vector<std::string> ProjectScripts::Projects() const {
  std::vector<std::string> result;
  try {
    const auto root = LocalPath(mEngineRoot / "projects");
    if (!fs::is_directory(root)) return result;
    for (const auto& entry : fs::directory_iterator(root)) {
      const auto name = entry.path().filename().u8string();
      const std::string key(name.begin(), name.end());
      std::error_code ec;
      if (ProjectName(key) && entry.is_directory(ec) && SamePath(fs::canonical(entry.path(), ec), entry.path()) && !ec) {
        result.push_back(key);
      }
    }
  } catch (const std::runtime_error&) {
    return {};
  }
  std::sort(result.begin(), result.end());
  return result;
}

bool ProjectScripts::Select(std::string_view name, bool allowMissing) {
  if (!name.empty() && !ProjectName(name)) return Report("Invalid project directory name.");
  if (!name.empty() && !allowMissing) {
    const auto projects = Projects();
    if (std::find(projects.begin(), projects.end(), name) == projects.end()) return Report("Project directory not found.");
  }
  if (name == mName) return true;
  if (IsCompiling()) return Report("Wait for the script build before changing the project.");
  if (mModule && mModule.use_count() > 1) return Report("Stop Play before changing the project.");
  if (OpeningVisualStudio()) mOpenWorker.request_stop();
  Unload();
  mState = BuildState::Idle;
  ++mScanGeneration;
  mObserved.reset();
  mAttemptedSnapshot.clear();
  mNextScan = {};
  mBuildStatus.clear();
  mMessages.clear();
  mName = name;
  ++mProjectRevision;
  mBuildLog.clear();
  mStatus = mName.empty() ? "No active project." : "Project selected. Use Tools to generate or compile its scripts.";
  mCatalog = {};
  mInputs = {};
  if (!mName.empty()) {
    try { mCatalog = ReadCatalog(Directory()); }
    catch (const std::exception& e) { Report(std::string("Gameplay settings were not loaded: ") + e.what()); }
    try { mInputs = ReadInputs(Directory()); }
    catch (const std::exception& e) { Report(std::string("Input settings were not loaded: ") + e.what()); }
  }
  return true;
}

fs::path ProjectScripts::Directory() const {
  return mName.empty() ? fs::path{} : mEngineRoot / "projects" / fs::path(std::u8string(mName.begin(), mName.end()));
}
fs::path ProjectScripts::SourceDirectory() const { return mName.empty() ? fs::path{} : Directory() / "Assets" / "Scripts"; }

bool ProjectScripts::Report(std::string message) {
  mStatus = std::move(message);
  Logger::log(1, "Project scripts: %s\n", mStatus.c_str());
  return false;
}

bool ProjectScripts::SaveCatalog(GameplayCatalog settings) {
  if (mName.empty() || IsCompiling() || (mModule && mModule.use_count() > 1)) return Report("Edit gameplay settings outside Play/build.");
  if (!ValidCatalog(settings)) return Report("Use unique identifier names for tags and layers; layer 0 is Default.");
  try {
    const auto directory = LocalPath(Directory());
    if (!fs::is_directory(directory)) return Report("Project directory not found.");
    const ScriptBuildLock lock(directory);
    // Do not silently overwrite an unrecognized or corrupt settings file.
    ReadCatalog(directory);
    YAML::Node node;
    node["version"] = 1;
    YAML::Node tags(YAML::NodeType::Sequence), layers(YAML::NodeType::Map);
    for (const auto& tag : settings.tags) tags.push_back(tag);
    for (unsigned i = 1; i < MaxGameplayLayers; ++i) if (!settings.layers[i].empty()) layers[i] = settings.layers[i];
    node["tags"] = tags;
    node["layers"] = layers;
    YAML::Node disabled(YAML::NodeType::Sequence);
    for (unsigned a = 0; a < MaxGameplayLayers; ++a) {
      for (unsigned b = a; b < MaxGameplayLayers; ++b) {
        if (settings.collisions.Allows(a, b)) continue;
        YAML::Node pair(YAML::NodeType::Sequence);
        pair.SetStyle(YAML::EmitterStyle::Flow);
        pair.push_back(a);
        pair.push_back(b);
        disabled.push_back(pair);
      }
    }
    if (disabled.size()) node["disabled-layer-collisions"] = disabled;
    const auto target = LocalPath(directory / "Gameplay.settings.yml");
    const auto temporary = LocalPath(directory / (L"Gameplay.settings." + std::to_wstring(GetCurrentProcessId()) + L".writing"));
    if (!CreateSource(temporary, YAML::Dump(node))) return Report("Could not stage gameplay settings.");
    if (!MoveFileExW(temporary.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
      DeleteFileW(temporary.c_str());
      return Report("Could not save gameplay settings; the previous file was not changed.");
    }
    mCatalog = std::move(settings);
    mStatus = "Gameplay settings saved.";
    return true;
  } catch (const std::exception& e) { return Report(e.what()); }
}

bool ProjectScripts::SaveInputs(InputCatalog settings) {
  if (mName.empty() || IsCompiling() || (mModule && mModule.use_count() > 1)) return Report("Edit input settings outside Play/build.");
  if (!ValidateInputCatalog(settings)) return Report("Invalid input name or binding range. Check the GLFW code and binding settings.");
  try {
    const auto directory = LocalPath(Directory());
    if (!fs::is_directory(directory)) return Report("Project directory not found.");
    const ScriptBuildLock lock(directory);
    ReadInputs(directory); // Preserve corrupt or unknown settings for manual repair.
    YAML::Node node;
    node["version"] = 1;
    YAML::Node entries(YAML::NodeType::Map);
    for (const auto& [name, input] : settings) {
      YAML::Node row;
      row["kind"] = InputKinds[static_cast<std::size_t>(input.kind)];
      YAML::Node binds(YAML::NodeType::Sequence);
      for (const auto& b : input.bindings) {
        YAML::Node bind;
        bind["device"] = InputDevicesNames[static_cast<std::size_t>(b.device)];
        bind["code"] = b.code;
        if (b.gamepad != 0) bind["gamepad"] = b.gamepad;
        if (b.component != 0) bind["component"] = b.component;
        if (b.deadzone != 0.15f) bind["deadzone"] = b.deadzone;
        if (b.sensitivity != 1.0f) bind["sensitivity"] = b.sensitivity;
        if (b.inverted) bind["inverted"] = true;
        binds.push_back(bind);
      }
      row["bindings"] = binds;
      entries[name] = row;
    }
    node["inputs"] = entries;
    const auto target = LocalPath(directory / InputFile);
    const auto temporary = LocalPath(directory / (L"Input.settings." + std::to_wstring(GetCurrentProcessId()) + L".writing"));
    const auto data = YAML::Dump(node);
    if (data.size() > MaxInputFileBytes || !CreateSource(temporary, data)) return Report("Could not stage input settings.");
    if (!MoveFileExW(temporary.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
      DeleteFileW(temporary.c_str());
      return Report("Could not save input settings; the previous file was not changed.");
    }
    mInputs = std::move(settings);
    mStatus = "Input settings saved.";
    return true;
  } catch (const std::exception& e) { return Report(e.what()); }
}

bool ProjectScripts::Create(std::string_view className) {
  if (IsCompiling()) return Report("Wait for the current script build.");
  if (mName.empty()) return Report("Select a project first.");
  if (!IsValidName(className) || className.size() > 80 || ReservedClassName(className)) {
    return Report("Use a C++ identifier (letters, digits, underscore; max. 80 characters), not a reserved filename.");
  }
  try {
    if (!fs::is_directory(LocalPath(Directory()))) return Report("Project directory not found.");
    const auto directory = LocalPath(SourceDirectory());
    fs::create_directories(directory);
    const std::string name(className);
    const auto header = LocalPath(directory / (name + ".h"));
    const auto source = LocalPath(directory / (name + ".cpp"));
    const auto templates = mEngineRoot / "src/scripting/templates";
    const auto headerText = ExpandTemplate(templates / "ScriptTemplate.h", name);
    const auto sourceText = ExpandTemplate(templates / "ScriptTemplate.cpp.in", name);
    if (fs::exists(header) || fs::exists(source) || !CreateSource(header, headerText)) {
      return Report("Could not create '" + name + "': a file may already exist.");
    }
    if (!CreateSource(source, sourceText)) {
      DeleteFileW(header.c_str()); // Only the header created by this call.
      return Report("Could not create " + name + ".cpp; no existing source was overwritten.");
    }
    ++mScanGeneration;
    mObserved.reset();
    mNextScan = {};
    if (GenerateProjectFiles()) mStatus = "Created " + name + ".h and .cpp; Visual Studio project updated.";
    else mStatus = "Script created, but project generation failed: " + mStatus;
    return true; // Sources are saved even when generation failed.
  } catch (const std::exception& error) {
    return Report(error.what());
  }
}

std::vector<fs::path> ProjectScripts::SourceFiles() const {
  std::vector<fs::path> paths;
  const auto root = LocalPath(SourceDirectory());
  if (!fs::exists(root)) return paths;
  for (const auto& entry : fs::recursive_directory_iterator(root)) {
    if (entry.is_directory()) { LocalPath(entry.path()); continue; }
    auto ext = entry.path().extension().wstring();
    for (auto& ch : ext) if (ch >= L'A' && ch <= L'Z') ch += L'a' - L'A';
    if ((ext == L".cpp" || ext == L".h" || ext == L".hpp" || ext == L".hh" || ext == L".hxx" || ext == L".inl") &&
        entry.is_regular_file()) {
      paths.push_back(LocalPath(entry.path()));
    }
  }
  std::sort(paths.begin(), paths.end());
  return paths;
}

ProjectScripts::Snapshot ProjectScripts::SourceSnapshot() const {
  Snapshot result;
  result.project = mName;
  // Non-cryptographic fingerprint, independent of file size/mtime alone.
  std::uint64_t hash = 14695981039346656037ull;
  const auto add = [&](std::string_view bytes) {
    for (unsigned char byte : bytes) hash = (hash ^ byte) * 1099511628211ull;
  };
  const auto addWide = [&](std::wstring_view value) {
    add(std::string_view(reinterpret_cast<const char*>(value.data()), value.size() * sizeof(wchar_t)));
    add("|");
  };
  const auto addFile = [&](const fs::path& path) {
    const auto before = fs::last_write_time(path);
    addWide(path.lexically_relative(mEngineRoot).generic_wstring());
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("A script build input could not be opened.");
    std::array<char, 16384> bytes;
    while (input.read(bytes.data(), bytes.size()) || input.gcount()) add(std::string_view(bytes.data(), input.gcount()));
    if (!input.eof() || fs::last_write_time(path) != before) throw std::runtime_error("Script inputs changed during scan.");
    add("|");
  };
  const auto files = SourceFiles();
  for (const auto& file : files) addFile(file);
  const auto api = mEngineRoot / "src/scripting";
  for (const auto* name : {"ScriptBehaviour.h", "ScriptComponent.h", "ScriptModule.h", "ScriptModuleEntry.cpp",
                            "ScriptRegistry.h", "ScriptTypes.h", "ScriptApi.h", "ScriptBuild.targets", "VisualStudioScripts.cpp"}) {
    const auto file = api / name;
    if (fs::exists(file)) addFile(file);
  }
  for (const auto* name : {"GameScripts.vcxproj", "GameScripts.props"}) {
    const auto file = Directory() / name;
    if (fs::is_regular_file(file)) addFile(LocalPath(file));
  }
  // MSBuild automatically discovers Directory.Build.* in ancestor directories.
  for (auto directory = Directory(); !directory.empty(); directory = directory.parent_path()) {
    for (const auto* name : {"Directory.Build.props", "Directory.Build.targets"}) {
      const auto file = directory / name;
      if (fs::is_regular_file(file)) addFile(file);
    }
    if (directory == directory.root_path()) break;
  }
  addWide(Configuration); addWide(Architecture);
  add(std::to_string(ModuleAbiTag));
  for (const auto* name : {L"VULKAN_SDK", L"GAMEENGINE_GLM_INCLUDE", L"CL", L"_CL_", L"LINK", L"INCLUDE", L"LIB", L"LIBPATH", L"VCToolsVersion", L"WindowsSDKVersion"}) {
    addWide(name);
    if (const auto* value = _wgetenv(name)) addWide(value);
  }
  result.signature = std::to_string(hash);
  const auto output = OutputDirectory();
  const auto receipt = LocalPath(output / "GameScripts.succeeded");
  const auto dll = LocalPath(output / "GameScripts.dll");
  if (fs::is_regular_file(receipt) && fs::is_regular_file(dll)) result.receipt = CheckReceipt(receipt, dll, Directory(), files);
  return result;
}

fs::path ProjectScripts::OutputDirectory() const {
  return LocalPath(Directory() / "Build/Scripts" / Architecture / Configuration);
}

bool ProjectScripts::NeedsBuild() const {
  return !mName.empty() && (!mBuilt || !mObserved || !mObserved->problem.empty() || !mObserved->HasOutput() ||
      mBuiltSnapshot != mObserved->signature || mLoadedReceipt != mObserved->receipt);
}

void ProjectScripts::PollChanges() {
  using namespace std::chrono;
  const auto now = steady_clock::now();
  if (mScan.valid() && mScan.wait_for(seconds(0)) == std::future_status::ready) {
    auto observed = mScan.get();
    if (observed->project == mName && observed->generation == mScanGeneration && !IsCompiling()) {
      const bool changed = !mObserved || observed->signature != mObserved->signature ||
                           observed->receipt != mObserved->receipt ||
                           observed->problem != mObserved->problem;
      if (changed) mChangedAt = now;
      mObserved = std::move(observed);
      if (changed && NeedsBuild() && (mState != BuildState::BuildFailed || mObserved->signature != mAttemptedSnapshot ||
          (mObserved->HasOutput() && mObserved->receipt != mFailedReceipt))) {
        mState = mObserved->HasOutput() && (!mBuilt || mObserved->receipt != mLoadedReceipt) ?
          BuildState::ReloadRequired : BuildState::ChangesDetected;
        mBuildStatus = mObserved->problem.empty() ? "Script inputs or build output changed." : mObserved->problem;
      }
    }
  }
  if (mName.empty() || mScan.valid() || IsCompiling() || now < mNextScan) return;
  mNextScan = now + milliseconds(350);
  try {
    mScan = std::async(std::launch::async, [root = mEngineRoot, name = mName, generation = mScanGeneration] {
      auto result = std::make_unique<Snapshot>();
      try {
        ProjectScripts inputs(root); inputs.mName = name;
        *result = inputs.SourceSnapshot();
      } catch (const std::exception& error) { result->problem = error.what(); }
      result->project = name;
      result->generation = generation;
      return result;
    });
  } catch (const std::exception& error) { Report(error.what()); }
}

void ProjectScripts::Update(bool editMode) {
  PumpVisualStudio();
  PumpBuild(editMode);
  if (!editMode) return;
  PollChanges();
  if (IsCompiling() || !mObserved || !mObserved->problem.empty() ||
      std::chrono::steady_clock::now() - mChangedAt < std::chrono::milliseconds(750)) return;
  if (mState == BuildState::ReloadRequired && mAutoReload) {
    Reload();
  } else if (mState == BuildState::ChangesDetected && mAutoCompile && mObserved->signature != mAttemptedSnapshot) {
    Compile();
  }
}

bool ProjectScripts::GenerateFiles() const {
  const auto directory = LocalPath(Directory());
  if (!fs::is_directory(directory)) throw std::runtime_error("Project directory not found.");
  LocalPath(directory / "GameScripts.sln");
  LocalPath(directory / "GameScripts.vcxproj");
  LocalPath(directory / "GameScripts.sln.generating");
  LocalPath(directory / "GameScripts.vcxproj.generating");
  LocalPath(directory / "GameScripts.vcxproj.filters");
  LocalPath(directory / "GameScripts.vcxproj.filters.generating");
  visualstudio::Generate(directory, mEngineRoot / "src/scripting", SourceFiles());
  return true;
}

bool ProjectScripts::GenerateProjectFiles() {
  if (IsCompiling()) return Report("Wait for the current script build.");
  if (mName.empty()) return Report("Select a project first.");
  try {
    const ScriptBuildLock lock(Directory());
    GenerateFiles();
    mStatus = "Generated GameScripts.sln, .vcxproj and .vcxproj.filters. Reload the project in Visual Studio if prompted.";
    return true;
  } catch (const std::exception& error) { return Report(error.what()); }
}

fs::path ProjectScripts::ScriptSource(const ScriptClass& type) const {
  if (type.sourceFile.empty() || mName.empty()) return {};
  try {
    fs::path file(std::u8string(type.sourceFile.begin(), type.sourceFile.end()));
    if (file.is_relative()) file = Directory() / file;
    const auto canonical = LocalPath(file.lexically_normal());
    const auto relative = canonical.lexically_relative(LocalPath(SourceDirectory()));
    return !relative.empty() && *relative.begin() != ".." && fs::is_regular_file(canonical) ? canonical : fs::path{};
  } catch (const std::exception&) { return {}; }
}

bool ProjectScripts::GenerateDebugProfile(const fs::path& executable) {
  if (mName.empty() || IsCompiling()) return Report("Select a project and wait for its current build.");
  try {
    const ScriptBuildLock lock(Directory());
    const auto profile = LocalPath(Directory() / "GameScripts.vcxproj.user");
    if (fs::exists(profile)) return Report("GameScripts.vcxproj.user already exists. Its settings were not changed.");
    visualstudio::GenerateDebugProfile(profile, executable, mEngineRoot);
    mStatus = "Created the optional Visual Studio debugger profile. Reload the project if it is already open.";
    return true;
  } catch (const std::exception& error) { return Report(error.what()); }
}

bool ProjectScripts::OpenVisualStudio(const fs::path& file, int line) {
  PumpVisualStudio();
  if (OpeningVisualStudio()) return Report("A Visual Studio request is already in progress.");
  try {
    const auto solution = Directory() / "GameScripts.sln";
    if (mName.empty()) return Report("Select a project first.");
    if (!fs::is_regular_file(solution) && !GenerateProjectFiles()) return false;
    std::promise<std::string> result;
    auto ready = result.get_future();
    mOpenWorker = std::jthread([solution, file, line, result = std::move(result)](std::stop_token stop) mutable {
      try {
        result.set_value(visualstudio::Open(visualstudio::Find(stop), solution, file, line, stop).message);
      } catch (const std::exception& error) { result.set_value(error.what()); }
      catch (...) { result.set_value("Unknown Visual Studio automation error."); }
    });
    mOpenResult = std::move(ready);
    mStatus = "Opening Visual Studio; waiting for confirmation from the matching solution...";
    return true; // Request accepted; not confirmation of a file open.
  } catch (const std::exception& error) { return Report(error.what()); }
}

void ProjectScripts::PumpVisualStudio() {
  if (mOpenResult.valid() && mOpenResult.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    Report(mOpenResult.get());
  }
}

bool ProjectScripts::Compile(bool loadImmediately) { return StartJob(true, false, loadImmediately); }
void ProjectScripts::CancelBuild() {
  if (!mBuild) return;
  mBuild->cancelled = true;
  mBuild->worker.request_stop();
}

bool ProjectScripts::Reload() { return StartJob(false); }
bool ProjectScripts::PreparePlay() { return StartJob(true, true); }

bool ProjectScripts::StartJob(bool compile, bool forPlay, bool loadImmediately) {
  if (mName.empty()) return Report("Select a project first.");
  if (IsCompiling()) return false;
  try {
    const auto directory = Directory();
    const auto root = mEngineRoot;
    const auto name = mName;
    if (compile && !forPlay) mBuildLog = directory / "Build/Scripts" / Architecture / Configuration / "build.log";
    ++mScanGeneration;
    if (mObserved) mAttemptedSnapshot = mObserved->signature;
    auto job = std::make_unique<BuildJob>();
    std::promise<BuildJob::Outcome> completed;
    job->result = completed.get_future();
    job->worker = std::jthread([root, name, compile, forPlay, loadImmediately, built = mBuilt, loaded = mBuiltSnapshot, loadedReceipt = mLoadedReceipt,
                                job = job.get(), completed = std::move(completed)](std::stop_token stop) mutable {
      BuildJob::Outcome outcome;
      try {
        ProjectScripts inputs(root); // Immutable worker view; no registry, UI or renderer callbacks.
        inputs.mName = name;
        if (!fs::is_directory(LocalPath(inputs.Directory()))) throw std::runtime_error("Project directory not found.");
        const auto output = inputs.OutputDirectory();
        fs::create_directories(output);
        Snapshot before;
        {
          const ScriptBuildLock lock(inputs.Directory());
          if (forPlay) {
            const auto observed = inputs.SourceSnapshot();
            if (built && observed.HasOutput() && observed.signature == loaded && observed.receipt == loadedReceipt) {
              outcome.unchanged = std::make_unique<Snapshot>(observed);
              completed.set_value(std::move(outcome));
              return;
            }
          }
          if (compile) inputs.GenerateFiles();
          before = inputs.SourceSnapshot();
        }
        outcome.attempted = before.signature;
        if (!compile && built && before.receipt == loadedReceipt && before.signature != loaded) {
          throw std::runtime_error("Script inputs changed since this DLL was loaded. Compile again.");
        }
        if (compile) {
          const auto tools = visualstudio::Find(stop);
          if (tools.msbuild.empty()) throw std::runtime_error("Visual Studio 2022 MSBuild with C++ tools not found.");
          const auto log = LocalPath(output / "build.log");
          outcome.log = log;
          std::ifstream stream;
          std::string partial;
          const auto readLog = [&] {
            if (!stream.is_open()) stream.open(log, std::ios::binary);
            if (!stream.is_open()) return;
            stream.clear();
            char buffer[8192];
            std::vector<BuildMessage> messages;
            while (!stop.stop_requested()) {
              stream.read(buffer, sizeof(buffer));
              if (stream.gcount() <= 0) break;
              partial.append(buffer, static_cast<std::size_t>(stream.gcount()));
              std::size_t offset = 0;
              for (std::size_t end; (end = partial.find('\n', offset)) != std::string::npos; offset = end + 1) {
                auto text = partial.substr(offset, end - offset);
                if (!text.empty() && text.back() == '\r') text.pop_back();
                try { messages.push_back(ParseBuildMessage(visualstudio::DecodeBuildOutput(text), inputs.Directory())); }
                catch (const std::exception&) { messages.push_back({BuildSeverity::Info, std::move(text)}); }
              }
              partial.erase(0, offset);
            }
            if (!messages.empty()) {
              std::scoped_lock lock(job->mutex);
              for (auto& message : messages) job->pending.push_back(std::move(message));
            }
          };
          const auto code = visualstudio::Build(tools, inputs.Directory() / "GameScripts.vcxproj", Configuration, Architecture, log, stop, readLog, true);
          if (!partial.empty()) {
            auto entry = ParseBuildMessage(visualstudio::DecodeBuildOutput(partial), inputs.Directory());
            std::scoped_lock lock(job->mutex);
            job->pending.push_back(std::move(entry));
          }
          if (code != 0) {
            throw std::runtime_error("MSBuild failed (exit code " + std::to_string(code) + "). The loaded DLL was not changed.");
          }
        }
        auto outputLock = std::make_unique<ScriptBuildLock>(inputs.Directory());
        const auto after = inputs.SourceSnapshot();
        if (before.signature != after.signature) {
          throw std::runtime_error("Script inputs changed during the operation. Compile again.");
        }
        if (!after.HasOutput()) throw std::runtime_error("No current successful build to reload. Compile the game scripts first.");
        if (stop.stop_requested()) throw std::runtime_error("Script operation cancelled.");
        static std::atomic_uint generation = 0;
        auto artifact = std::make_unique<PreparedModule>();
        artifact->lock = std::move(outputLock);
        artifact->compile = compile;
        artifact->forceReload = loadImmediately;
        artifact->snapshot = after;
        const auto stem = L"GameScripts.loaded." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(++generation);
        artifact->file = LocalPath(output / (stem + L".dll"));
        fs::copy_file(LocalPath(output / "GameScripts.dll"), artifact->file);
        if (fs::is_regular_file(output / "GameScripts.pdb")) {
          // Keep the original PDB basename for VS. Keep the DLL beside its native dependencies.
          const auto symbols = LocalPath(output / (stem + L".symbols"));
          if (!fs::create_directory(symbols)) throw std::runtime_error("Shadow symbol directory already exists.");
          artifact->pdb = symbols / "GameScripts.pdb";
          fs::copy_file(LocalPath(output / "GameScripts.pdb"), artifact->pdb);
        }
        const auto verified = inputs.SourceSnapshot();
        if (after.receipt != verified.receipt || after.signature != verified.signature) {
          throw std::runtime_error("Script inputs or the build output changed while staging the module.");
        }
        outcome.artifact = std::move(artifact);
      } catch (const std::exception& error) { outcome.failure = error.what(); }
      catch (...) { outcome.failure = "Unknown script build error."; }
      completed.set_value(std::move(outcome));
    });
    mBuild = std::move(job);
    if (compile) mMessages.clear();
    mState = compile ? BuildState::Compiling : BuildState::ReloadRequired;
    mBuildStatus = compile ? "MSBuild is running in the background..." : "Checking and staging the built DLL...";
    return true;
  } catch (const std::exception& error) { return Report(error.what()); }
}

void ProjectScripts::PumpBuild(bool safeToReload, bool forceReload) {
  if (!mBuild) return;
  const bool finished = mBuild->result.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
  std::vector<BuildMessage> batch;
  {
    std::unique_lock lock(mBuild->mutex, std::try_to_lock);
    if (!lock.owns_lock()) return;
    batch.swap(mBuild->pending);
  }
  for (auto& message : batch) mMessages.push_back(std::move(message));
  constexpr std::size_t limit = 5000;
  if (mMessages.size() > limit) mMessages.erase(mMessages.begin(), mMessages.end() - limit);
  if (!finished) return;
  auto outcome = mBuild->result.get();
  if (mBuild->cancelled) outcome.failure = "Script operation cancelled. The loaded DLL was not changed.";
  mBuild.reset();
  mNextScan = {};
  if (!outcome.log.empty()) mBuildLog = std::move(outcome.log);
  if (!outcome.failure.empty()) {
    if (!outcome.attempted.empty()) mAttemptedSnapshot = std::move(outcome.attempted);
    const auto& failure = outcome.failure;
    mState = BuildState::BuildFailed;
    mFailedReceipt = outcome.artifact ? outcome.artifact->snapshot.receipt : (mObserved ? mObserved->receipt : std::string{});
    mBuildStatus = failure;
    mMessages.push_back({BuildSeverity::Error, failure});
    Report(failure);
    return;
  }
  if (outcome.unchanged) {
    mObserved = std::move(outcome.unchanged);
    mState = BuildState::BuildSuccessful;
    mBuildStatus = "The loaded script module is current.";
    return;
  }
  auto& artifact = *outcome.artifact;
  mObserved = std::make_unique<Snapshot>(artifact.snapshot);
  mState = BuildState::ReloadRequired;
  mBuildStatus = "The built module is ready to reload.";
  if (safeToReload && (!artifact.compile || mAutoReload || forceReload || artifact.forceReload)) AdoptModule(artifact);
}

bool ProjectScripts::OpenBuildLog() {
  if (mBuildLog.empty() || !fs::is_regular_file(mBuildLog)) return Report("No build log is available yet.");
  auto result = ShellExecuteW(nullptr, L"open", mBuildLog.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  if (reinterpret_cast<INT_PTR>(result) <= 32) return Report("Windows could not open build.log.");
  return true;
}

bool ProjectScripts::AdoptModule(PreparedModule& artifact) {
  // Called on the engine thread at a frame boundary, never from a worker.
  const auto load = [&]() -> bool {
    if (mModule && mModule.use_count() > 1) return Report("The current script module is still in use.");
    const auto copy = artifact.file;
    const auto module = LoadLibraryExW(copy.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    const auto error = module ? 0 : GetLastError();
    const auto candidate = std::shared_ptr<void>(module, [copy, pdb = artifact.pdb](void* handle) {
      if (handle) FreeLibrary(static_cast<HMODULE>(handle));
      DeleteFileW(copy.c_str());
      if (!pdb.empty()) { DeleteFileW(pdb.c_str()); RemoveDirectoryW(pdb.parent_path().c_str()); }
    });
    if (!module) return Report("Could not load GameScripts.dll (Windows error " + std::to_string(error) + ").");
    const auto version = reinterpret_cast<ModuleVersionFunction>(GetProcAddress(module, "GameEngineScriptModuleVersion"));
    const auto registerScripts = reinterpret_cast<ModuleRegistrationFunction>(GetProcAddress(module, "GameEngineRegisterScripts"));
    if (!version || version() != ModuleAbiTag || !registerScripts) return Report("DLL API, compiler or build configuration does not match the engine.");
    ScriptRegistry registry;
    try {
      if (!registerScripts(registry)) return Report("Script registration failed: check for duplicate class IDs or invalid property declarations.");
    } catch (const std::exception& error) {
      return Report(std::string("Script registration failed: ") + error.what());
    } catch (...) {
      return Report("Script registration failed with an unknown exception.");
    }
    Unload();
    mModule = candidate;
    artifact.pdb.clear();
    artifact.file.clear(); // The shared lease owns the shadow file now.
    mRegistry = std::move(registry);
    mBuiltSnapshot = artifact.snapshot.signature;
    mLoadedReceipt = artifact.snapshot.receipt;
    mBuilt = true;
    ++mModuleRevision;
    mStatus = "Loaded " + std::to_string(mRegistry.Classes().size()) + " script class(es) for " + mName + ".";
    return true;
  };
  bool loaded = false;
  try { loaded = load(); }
  catch (const std::exception& error) { Report(error.what()); }
  mState = loaded ? BuildState::BuildSuccessful : BuildState::BuildFailed;
  mBuildStatus = mStatus;
  if (!loaded) {
    mFailedReceipt = artifact.snapshot.receipt;
    mMessages.push_back({BuildSeverity::Error, mStatus});
  }
  return loaded;
}

} // namespace scripting
