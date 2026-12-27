#pragma once

#include <filesystem>
#include <future>
#include <thread>
#include <chrono>
#include <array>

#include "ScriptRegistry.h"
#include "InputActions.h"
#include "LayerCollisionMatrix.h"
#include "ScriptBuildConsole.h"

namespace scripting {

struct GameplayCatalog {
  std::set<std::string, std::less<>> tags;
  std::array<std::string, MaxGameplayLayers> layers{"Default"};
  LayerCollisionMatrix collisions;
};

enum class BuildState { Idle, ChangesDetected, Compiling, BuildSuccessful, BuildFailed, ReloadRequired };
const char* BuildStateName(BuildState state);

class ProjectScripts {
public:
  explicit ProjectScripts(std::filesystem::path engineRoot);
  ~ProjectScripts();
  ProjectScripts(const ProjectScripts&) = delete;
  ProjectScripts& operator=(const ProjectScripts&) = delete;

  // Direct projects/ child names, no directory browsing or code execution on selection.
  std::vector<std::string> Projects() const;
  bool Select(std::string_view name, bool allowMissing = false);
  const std::string& Name() const { return mName; }
  std::filesystem::path Directory() const;
  std::filesystem::path SourceDirectory() const;
  const ScriptRegistry& Registry() const { return mRegistry; }
  const std::string& Status() const { return mStatus; }
  const std::filesystem::path& BuildLog() const { return mBuildLog; }
  bool NeedsBuild() const;
  BuildState State() const { return mState; }
  bool IsCompiling() const { return mBuild != nullptr; }
  const auto& Messages() const { return mMessages; }
  const std::string& BuildStatus() const { return mBuildStatus; }
  void PumpBuild(bool safeToReload, bool forceReload = false);
  void Update(bool editMode);
  bool AutoCompile() const { return mAutoCompile; }
  bool AutoReload() const { return mAutoReload; }
  void SetAutoCompile(bool value) { mAutoCompile = value; }
  void SetAutoReload(bool value) { mAutoReload = value; }
  bool OpenBuildLog();
  std::shared_ptr<void> ModuleLease() const { return mModule; }
  bool Create(std::string_view className);
  bool GenerateProjectFiles();
  bool OpenVisualStudio(const std::filesystem::path& file = {}, int line = 0);
  void PumpVisualStudio();
  bool OpeningVisualStudio() const { return mOpenResult.valid(); }
  // Compile and Reload must run only while no live ScriptComponents exist.
  bool Compile(bool loadImmediately = false);
  void CancelBuild();
  std::uint64_t ProjectRevision() const { return mProjectRevision; }
  std::uint64_t ModuleRevision() const { return mModuleRevision; }
  bool GenerateDebugProfile(const std::filesystem::path& engineExecutable);
  std::filesystem::path ScriptSource(const ScriptClass& type) const;
  bool PreparePlay(); // Fresh input check before running existing code.
  bool Reload();
  const GameplayCatalog& Catalog() const { return mCatalog; }
  bool SaveCatalog(GameplayCatalog settings);
  const InputCatalog& Inputs() const { return mInputs; }
  bool SaveInputs(InputCatalog settings);

private:
  struct BuildJob;
  void Unload();
  bool GenerateFiles() const;
  struct Snapshot;
  struct PreparedModule;
  bool StartJob(bool compile, bool forPlay = false, bool loadImmediately = false);
  bool AdoptModule(PreparedModule& artifact);
  void PollChanges();
  bool Report(std::string message);
  std::vector<std::filesystem::path> SourceFiles() const;
  Snapshot SourceSnapshot() const;
  std::filesystem::path OutputDirectory() const;

  std::unique_ptr<BuildJob> mBuild;
  std::future<std::unique_ptr<Snapshot>> mScan;
  std::unique_ptr<Snapshot> mObserved;
  std::string mAttemptedSnapshot;
  std::chrono::steady_clock::time_point mNextScan{}, mChangedAt{};
  bool mAutoCompile = false, mAutoReload = true;
  unsigned mScanGeneration = 0;
  BuildState mState = BuildState::Idle;
  std::vector<BuildMessage> mMessages;
  std::string mBuildStatus;
  std::future<std::string> mOpenResult;
  std::jthread mOpenWorker;
  std::filesystem::path mEngineRoot;
  std::filesystem::path mBuildLog;
  std::string mLoadedReceipt, mFailedReceipt;
  std::string mName;
  std::string mStatus;
  std::string mBuiltSnapshot;
  bool mBuilt = false;
  std::uint64_t mProjectRevision = 0, mModuleRevision = 0;
  std::shared_ptr<void> mModule;
  ScriptRegistry mRegistry;
  GameplayCatalog mCatalog;
  InputCatalog mInputs;
};

} // namespace scripting
