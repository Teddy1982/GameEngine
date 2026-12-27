#include "VkRenderer.h"

#include <algorithm>
#include <limits>

#include "../editor/User_interface_globals.h"
#include "../scripting/ScriptInstanceActor.h"
#include "../tools/AudioManager.h"
#include "../tools/Camera.h"
#include "../tools/Logger.h"
#include "../tools/PlaySceneAssets.h"
#include "../tools/PrefabAssets.h"
#include "../tools/SceneObjectIds.h"

BehaviorManager& VkRenderer::activeBehaviors() {
  return mPlayBehaviors ? *mPlayBehaviors : *mBehaviorManager;
}

VkRenderer::ResidentModelAssets VkRenderer::residentModelAssets(const std::filesystem::path& project) {
  ResidentModelAssets resident;
  if (project.empty()) return resident;
  const auto& models = mModelInstCamData.micModelList;
  for (std::size_t i = 1; i < models.size(); ++i) { // Skip renderer sentinel.
    const auto& model = models[i];
    const auto path = model->getModelFileNamePath();
    if (path.empty()) continue;
    if (const auto key = prefab::MakeAssetReference(project, std::filesystem::path(std::u8string(path.begin(), path.end()))))
      resident.try_emplace(*key, model);
  }
  return resident;
}

std::shared_ptr<const VkRenderer::PlayLevelSet> VkRenderer::preparePlayLevelSet(
    const decltype(ModelInstanceCamData::micLevels)& levels, bool entry) {
  auto prepared = std::make_shared<PlayLevelSet>();
  prepared->levels = levels;
  prepared->entry = entry;
  std::vector<glm::vec3> vertices;
  std::vector<std::uint32_t> indices;
  std::vector<navigation::GroundNavigation::Face> faces;
  AABB box;
  box.clear();
  constexpr std::size_t MaxVertices = 500000, MaxIndices = 1500000;
  for (const auto& level : levels) {
    if (!level || !level->getTriangleCount()) continue;
    const auto transform = level->getWorldTransformMatrix();
    const bool mirrored = glm::determinant(glm::mat3(transform)) < 0;
    const auto& meshes = level->getLevelMeshes();
    for (std::size_t m = 0; m < meshes.size(); ++m) {
      const auto& mesh = meshes[m];
      if (mesh.indices.empty()) continue;
      if (mesh.indices.size() % 3 || mesh.vertices.size() > MaxVertices - vertices.size() ||
          mesh.indices.size() > MaxIndices - indices.size()) return {};
      const auto base = static_cast<std::uint32_t>(vertices.size());
      for (const auto& vertex : mesh.vertices) {
        const glm::vec3 p = transform * glm::vec4(glm::vec3(vertex.position), 1);
        if (!scripting::IsFinite(p)) return {};
        vertices.push_back(p);
        box.addPoint(p);
      }
      for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
        const auto a = mesh.indices[i], b = mesh.indices[i + (mirrored ? 2 : 1)], c = mesh.indices[i + (mirrored ? 1 : 2)];
        if (a >= mesh.vertices.size() || b >= mesh.vertices.size() || c >= mesh.vertices.size()) return {};
        indices.insert(indices.end(), {base + a, base + b, base + c});
        if (!entry && faces.size() <= navigation::GroundNavigation::MaxFaces)
          faces.push_back({vertices[base + a], vertices[base + b], vertices[base + c]});
      }
      prepared->audioFaces.push_back({indices.size() / 3, level, level->getMeshMaterial(m)});
    }
  }
  if (!(prepared->physics = mPhysX.prepareLevel(vertices, indices))) return {};
  if (entry) {
    prepared->navigation = mScriptNavigation;
    prepared->bounds = mWorldBoundaries;
    prepared->octree = mOctree;
    prepared->minimap = mRenderData.rdLevelWireframeMiniMapMesh;
  } else {
    if (!faces.empty()) {
      auto navigation = std::make_shared<navigation::GroundNavigation>();
      if (navigation->Rebuild(faces, mRenderData.rdMaxLevelGroundSlopeAngle)) prepared->navigation = std::move(navigation);
      else Logger::log(1, "Scene: script navigation unavailable for this level set\n");
    }
    auto min = mRenderData.rdDefaultWorldStartPos;
    auto size = mRenderData.rdDefaultWorldSize;
    if (!vertices.empty()) {
      min = box.getMinPos();
      size = glm::max(box.getMaxPos() - min, glm::vec3(.01f));
      if (!scripting::IsFinite(size)) return {};
    }
    prepared->minimap = std::make_shared<VkLineMesh>(); // Never show the entry mesh for another level.
    prepared->bounds = std::make_shared<BoundingBox3D>(min, size);
    prepared->octree = std::make_shared<Octree>(prepared->bounds, mRenderData.rdOctreeThreshold, mRenderData.rdOctreeMaxDepth);
    prepared->octree->mInstanceGetBoundingBoxCallbackFunction = [this](int index) {
      return mModelInstCamData.micAssimpInstances.at(index)->getBoundingBox();
    };
  }
  return prepared;
}

void VkRenderer::restorePlayLevels() {
  if (!mActivePlayLevels) return;
  const auto& entry = mScriptScenes.at(std::string(scripting::ScriptEntryScene)).levels;
  mPhysX.activateLevel(entry->physics);
  mModelInstCamData.micLevels = std::move(mPlayEntryLevels);
  mOctree = entry->octree;
  mRenderData.rdLevelWireframeMiniMapMesh = entry->minimap;
  mWorldBoundaries = entry->bounds;
  mRenderData.rdWorldStartPos = mWorldBoundaries->getFrontTopLeft();
  mRenderData.rdWorldSize = mWorldBoundaries->getSize();
  mActivePlayLevels.reset();
  updateLevelTriangleCount();
}

void VkRenderer::retireImportedPlayLevels() {
  mRetiredPlayLevels.splice(mRetiredPlayLevels.end(), mImportedPlayLevels);
}

void VkRenderer::releaseRetiredPlayLevels() {
  for (const auto& level : mRetiredPlayLevels) level->cleanup(mRenderData);
  mRetiredPlayLevels.clear();
}

void VkRenderer::captureScriptScenes() {
  mScriptScenes.clear();
  auto& entry = mScriptScenes[std::string(scripting::ScriptEntryScene)];
  entry.ui = mModelInstCamData.micGameUI;
  entry.controlled = mPlayEntrySelection;
  entry.selectedCamera = mModelInstCamData.micSelectedCamera;
  const auto& instances = mModelInstCamData.micAssimpInstances;
  for (std::size_t i = 1; i < instances.size(); ++i) {
    const auto& instance = instances[i]; // The authored list owns non-null instances after slot zero.
    auto settings = instance->getInstanceSettings();
    const auto object = std::ranges::find_if(gameObjectHierarchy.gameObjects,
        [&](const auto& candidate) { return candidate.instance == instance; });
    if (object != gameObjectHierarchy.gameObjects.end()) settings.isObjectName = object->name;
    entry.objects.push_back({instance->getModel(), std::move(settings)});
  }
  for (const auto& camera : mModelInstCamData.micCameras) {
    auto settings = camera->getCameraSettings();
    const auto found = std::ranges::find(instances, settings.csInstanceToFollow.lock());
    settings.csInstanceToFollow.reset();
    const auto target = found == instances.end() ? 0u : static_cast<std::size_t>(found - instances.begin());
    entry.cameras.push_back({std::move(settings), target});
  }
  const auto project = mProjectScripts.Directory();
  if (mProjectScripts.Name().empty()) { mGameUIRenderer.PrepareAssets(mRenderData, {}, {&entry.ui}); return; }
  auto assets = play_scene::ReadCatalog(project);

  const auto resident = residentModelAssets(project);
  decltype(ModelInstanceCamData::micLevels) authoredLevels = mModelInstCamData.micLevels;
  std::map<std::string, std::shared_ptr<AssimpLevel>, std::less<>> residentLevels;
  for (const auto& level : authoredLevels) {
    const auto path = level->getLevelFileNamePath();
    if (!path.empty()) if (const auto key = prefab::MakeAssetReference(project, std::filesystem::path(std::u8string(path.begin(), path.end()))))
      residentLevels.try_emplace(*key, level);
  }
  std::map<std::vector<std::string>, std::shared_ptr<const PlayLevelSet>> levelSets;
  std::size_t importAttempts = 0;
  std::uintmax_t remainingImportBytes = 64ull * 1024 * 1024;
  constexpr std::size_t MaxSets = 4, MaxImports = 8;
  bool attemptedEntryLevels = false;
  for (auto& [name, asset] : assets) {
    SceneSnapshot snapshot;
    snapshot.ui = asset.ui;
    snapshot.controlled = asset.controlled;
    snapshot.selectedCamera = asset.selectedCamera;
    bool resolved = true;
    for (const auto& object : asset.objects) {
      const auto model = prefab::FindResidentModel(project, resident, object.isModelFile);
      if (!model) { resolved = false; break; }
      const auto clips = model->getAnimClips().size();
      if (clips && (object.isFirstAnimClipNr >= clips || object.isSecondAnimClipNr >= clips)) { resolved = false; break; }
      for (const auto& [unused, source] : object.isAudioSources)
        if (!source.asset.empty() && !asset.soundAssets.contains(source.asset) &&
            !mModelInstCamData.micSoundAssets.contains(source.asset)) { resolved = false; break; }
      if (!resolved) break;
      auto settings = static_cast<const InstanceSettings&>(object);
      settings.isModelFile = model->getModelFileName();
      snapshot.objects.push_back({model, std::move(settings)});
    }
    if (!resolved) {
      Logger::log(1, "Scene: skipping '%s'; load its models and sound assets into the editor scene and verify clip indices\n", name.c_str());
      continue;
    }
    if (asset.levels) {
      const auto& key = *asset.levels;
      if (const auto cached = levelSets.find(key); cached != levelSets.end()) snapshot.levels = cached->second;
      else if (levelSets.size() < MaxSets) {
        decltype(authoredLevels) chosen{authoredLevels.front()}; // Keep the renderer's null-level sentinel.
        for (const auto& path : key) {
          const auto file = prefab::ResolveAsset(project, path);
          std::shared_ptr<AssimpLevel> match;
          for (const auto& [residentPath, level] : residentLevels) {
            if (residentPath == path) { match = level; break; }
            const auto candidate = prefab::ResolveAsset(project, residentPath);
            std::error_code ec;
            if (file && candidate && std::filesystem::equivalent(*file, *candidate, ec) && !ec) match = level;
          }
          if (!match && !residentLevels.contains(path) && file && importAttempts < MaxImports &&
              play_scene::ReserveLevelImport(*file, remainingImportBytes)) {
            ++importAttempts;
            // Cache successes and failures for this Play session; never add a level to the editor list.
            auto& imported = residentLevels.try_emplace(path).first->second;
            auto level = std::make_shared<AssimpLevel>();
            mImportedPlayLevels.push_back(level); // Register for cleanup before allocating Vulkan resources.
            const auto utf8 = file->generic_u8string();
            try {
              if (level->loadLevel(mRenderData, std::string(utf8.begin(), utf8.end()), 0, true)) imported = level;
            } catch (const std::exception& e) {
              Logger::log(1, "Scene: level import failed for '%s': %s\n", path.c_str(), e.what());
            }
            if (!imported) {
              level->cleanup(mRenderData); // Unpublished; uploads from the loader are synchronous.
              mImportedPlayLevels.pop_back();
              Logger::log(1, "Scene: unable to import '%s'\n", path.c_str());
            }
            match = imported;
          }
          if (!match) { resolved = false; break; }
          chosen.push_back(std::move(match));
        }
        if (resolved) {
          if (!attemptedEntryLevels) {
            attemptedEntryLevels = true;
            entry.levels = preparePlayLevelSet(authoredLevels, true);
          }
          if (entry.levels) snapshot.levels = preparePlayLevelSet(chosen, false);
        }
        levelSets.emplace(key, snapshot.levels);
      }
      if (!snapshot.levels) {
        Logger::log(1, "Scene: skipping '%s'; level set is unavailable or exceeds the preparation budget\n", name.c_str());
        continue;
      }
    }
    for (const auto& settings : asset.cameras) {
      std::size_t target = 0;
      for (std::size_t i = 0; i < asset.objects.size(); ++i)
        if (std::ranges::find(asset.objects[i].eisCameraNames, settings.csCamName) != asset.objects[i].eisCameraNames.end()) {
          target = i + 1;
          break;
        }
      snapshot.cameras.push_back({settings, target});
    }
    if (!asset.soundAssets.empty())
      snapshot.soundAssets = std::make_shared<const SoundAssetMap>(std::move(asset.soundAssets));
    mScriptScenes.emplace(name, std::move(snapshot));
  }
  for (auto& [unused, snapshot] : mScriptScenes) if (!snapshot.levels) snapshot.levels = entry.levels;
  std::vector<const game_ui::Document*> ui;
  for (const auto& [unused, snapshot] : mScriptScenes) ui.push_back(&snapshot.ui);
  mGameUIRenderer.PrepareAssets(mRenderData, project, ui);
}

std::optional<scripting::PreparedScriptScene> VkRenderer::prepareScriptScene(std::string_view name) {
  auto prepare = beginScriptScenePreparation(name);
  if (!prepare) return {};
  // Synchronous path (Play entry and legacy LoadScene): one object batch, then finalization.
  auto step = prepare((std::numeric_limits<std::size_t>::max)());
  if (step && !step->ready) step = prepare(0);
  return step ? std::move(step->ready) : std::nullopt;
}

scripting::ScriptScenePreparation VkRenderer::beginScriptScenePreparation(std::string_view name) {
  const auto found = mScriptScenes.find(name);
  if (found == mScriptScenes.end()) return {};
  const auto& snapshot = found->second;
  struct Staged {
    decltype(mModelInstCamData.micAssimpInstances) active;
    decltype(mModelInstCamData.micAssimpInstancesPerModel) perModel;
    decltype(mScriptHiddenInstances) hidden;
    PlayCameras cameras;
    game_ui::Document ui;
    std::shared_ptr<BehaviorManager> behaviors;
    int controlled = 0;
    decltype(ModelInstanceCamData::micLevels) levels;
    std::vector<std::shared_ptr<AssimpInstance>> authored{nullptr};
    std::vector<int> activeIndex;
    std::vector<scripting::ScriptBinding> bindings;
    std::vector<const AssimpInstance*> retainedActiveOwners; // Held alive by staged active membership.
    std::size_t next = 0;
  };
  auto staged = std::make_shared<Staged>();
  const auto levelSet = snapshot.levels;
  if (levelSet) staged->levels = levelSet->levels;
  staged->ui = snapshot.ui;
  auto* audio = mModelInstCamData.micAudioManager;
  // Keep the shared resident model list and level geometry. No disk IO or Vulkan allocations here.
  for (const auto& model : mModelInstCamData.micModelList) staged->perModel.try_emplace(model->getModelFileName());
  const auto nullModel = mModelInstCamData.micModelList.front();
  auto nullInstance = std::make_shared<AssimpInstance>(nullModel);
  staged->active.push_back(nullInstance);
  staged->perModel.at(nullModel->getModelFileName()).push_back(nullInstance);
  staged->authored.reserve(snapshot.objects.size() + 1);
  staged->activeIndex.assign(snapshot.objects.size() + 1, -1);
  staged->activeIndex[0] = 0;
  staged->bindings.reserve(snapshot.objects.size());
  staged->behaviors = std::make_shared<BehaviorManager>();
  staged->behaviors->setNodeActionCallback(mInstanceNodeActionCallbackFunction);
  // The immutable Play catalog outlives this continuation. Stop drops it before clearing the catalog.
  return [this, staged, source = &snapshot, audio, levelSet](std::size_t budget)
      -> std::optional<scripting::ScriptScenePreparationStep> {
    const auto& snapshot = *source;
    auto& authored = staged->authored;
    auto& activeIndex = staged->activeIndex;
    auto& bindings = staged->bindings;
    if (staged->next < snapshot.objects.size()) {
      const auto end = staged->next + std::min(budget, snapshot.objects.size() - staged->next);
      for (; staged->next < end; ++staged->next) {
        const auto i = staged->next;
        const auto& object = snapshot.objects[i];
        auto instance = std::make_shared<AssimpInstance>(object.model);
        if (!object.settings.isSceneObjectId.empty() && !instance->initializeSceneObjectId(object.settings.isSceneObjectId)) return {};
        auto settings = object.settings;
        settings.isPrefabLink.reset(); // Editor provenance is not runtime state.
        instance->setInstanceSettings(std::move(settings));
        instance->setRotation(object.settings.isWorldRotation);
        authored.push_back(instance);
        if (object.settings.isGameplay.active) {
          activeIndex[i + 1] = static_cast<int>(staged->active.size());
          staged->active.push_back(instance);
          staged->perModel.at(object.model->getModelFileName()).push_back(instance);
        } else {
          instance->scriptInactive = true;
          staged->hidden.emplace(instance.get(), instance);
        }
        bindings.push_back(scripting::BindScriptInstance(instance, audio, &mPhysX, object.settings.isObjectName));
        if (const auto it = mModelInstCamData.micBehaviorData.find(object.settings.isNodeTreeName);
            it != mModelInstCamData.micBehaviorData.end()) staged->behaviors->addInstance(instance, it->second);
      }
      return scripting::ScriptScenePreparationStep{0.9f * float(staged->next) / float(snapshot.objects.size())};
    }
    for (std::size_t i = 1; i < authored.size(); ++i) {
      const auto target = snapshot.objects[i - 1].settings.isPathTargetInstance;
      authored[i]->setPathTargetInstanceId(target > 0 && static_cast<std::size_t>(target) < activeIndex.size() ? activeIndex[target] : -1);
    }
    std::vector<scene_object_ids::Link> links;
    links.reserve(bindings.size());
    for (std::size_t i = 0; i < bindings.size(); ++i) {
      const auto& instance = authored[i + 1];
      links.push_back({instance->getSceneObjectId(), instance->getSceneParentId(), instance->supportsAuthoredParenting()});
    }
    const auto parents = scene_object_ids::ResolveParents(links);
    for (std::size_t i = 0; i < bindings.size(); ++i) {
      bindings[i].initialParent = parents[i];
      if (!links[i].parent.empty() && !parents[i])
        Logger::log(1, "Scene: ignored invalid parent link for '%s'\n", bindings[i].name.c_str());
    }
    if (snapshot.controlled > 0 && static_cast<std::size_t>(snapshot.controlled) < activeIndex.size())
      staged->controlled = std::max(0, activeIndex[snapshot.controlled]);
    std::vector<std::shared_ptr<Camera>> cameras;
    for (const auto& source : snapshot.cameras) {
      auto camera = std::make_shared<Camera>();
      auto settings = source.settings;
      if (source.target && source.target < authored.size()) settings.csInstanceToFollow = authored[source.target];
      camera->setCameraSettings(std::move(settings));
      cameras.push_back(std::move(camera));
    }
    staged->cameras.Start(cameras, snapshot.selectedCamera);
    if (!staged->cameras.Active()) return {};
    return scripting::ScriptScenePreparationStep{1.0f, scripting::PreparedScriptScene{std::move(bindings), [this, staged, audio, levelSet, assets = snapshot.soundAssets] {
      // Outgoing callbacks and their instances have already been destroyed by ScriptRuntime.
      updateControlledInstance(nullptr);
      mRuntimeFollowCamera.reset();
      mPhysX.replacePlayScene(staged->retainedActiveOwners, levelSet ? levelSet->physics : nullptr);
      if (audio) audio->replacePlaySceneAudio(assets, staged->retainedActiveOwners);
      if (levelSet) {
        if (!mActivePlayLevels) mPlayEntryLevels = std::move(mModelInstCamData.micLevels);
        mModelInstCamData.micLevels = std::move(staged->levels);
        mOctree = levelSet->octree;
        mRenderData.rdLevelWireframeMiniMapMesh = levelSet->minimap;
        mWorldBoundaries = levelSet->bounds;
        mRenderData.rdWorldStartPos = mWorldBoundaries->getFrontTopLeft();
        mRenderData.rdWorldSize = mWorldBoundaries->getSize();
        mActivePlayLevels = levelSet;
        updateLevelTriangleCount();
      }
      mPlayBehaviors = std::move(staged->behaviors);
      mModelInstCamData.micAssimpInstances = std::move(staged->active);
      mModelInstCamData.micAssimpInstancesPerModel = std::move(staged->perModel);
      mScriptHiddenInstances = std::move(staged->hidden);
      mPlayCameras.Replace(std::move(staged->cameras));
      mPlayGameUI = std::move(staged->ui);
      cancelGameUIPointer(); // Preserve ownership of held mouse buttons, but never click into the replacement scene.
      mModelInstCamData.micSelectedInstance = staged->controlled;
      assignInstanceIndices();
      updateTriangleCount();
      resetCollisionData();
      // Held input is retained, no press/release, scroll or mouse motion carries over.
      mActionChanges.clear();
      mActionScroll = glm::vec2(0);
      mHaveScriptMouse = false;
      mScriptInput.pressed.clear(); mScriptInput.released.clear();
      mInputActions.Reset();
    }, levelSet ? levelSet->navigation : mScriptNavigation,
    [this, staged](std::span<const scripting::PersistentScriptObject> retained) {
      // Resolve against live Play membership only at commit, not when async preparation starts.
      // Append after the authored slots so controlled/camera/path indices remain unchanged.
      const auto& active = mModelInstCamData.micAssimpInstances;
      for (const auto& entry : retained) {
        std::shared_ptr<AssimpInstance> instance;
        if (entry.active) {
          const auto it = std::ranges::find_if(active, [&](const auto& item) { return item.get() == entry.ownerKey; });
          if (it != active.end() && it != active.begin()) instance = *it;
        } else if (const auto it = mScriptHiddenInstances.find(entry.ownerKey); it != mScriptHiddenInstances.end()) {
          instance = it->second;
        }
        if (!instance || instance->scriptInactive == entry.active) return false;
        if (entry.active) {
          const auto group = staged->perModel.find(instance->getModel()->getModelFileName());
          if (group == staged->perModel.end()) return false;
          group->second.push_back(instance);
          staged->retainedActiveOwners.push_back(instance.get());
          staged->active.push_back(std::move(instance));
        } else if (!staged->hidden.try_emplace(entry.ownerKey, std::move(instance)).second) return false;
      }
      return true;
    }}};
  };
}

scripting::ScriptWorld VkRenderer::makeScriptWorld() {
  const auto project = mProjectScripts.Directory();
  const auto find = [this](const void* key) {
    auto& instances = mModelInstCamData.micAssimpInstances;
    return std::ranges::find_if(instances, [&](const auto& instance) { return instance.get() == key; });
  };
  const auto publish = [this](const std::shared_ptr<AssimpInstance>& instance) {
    auto& instances = mModelInstCamData.micAssimpInstances;
    auto& group = mModelInstCamData.micAssimpInstancesPerModel[instance->getModel()->getModelFileName()];
    group.push_back(instance);
    try { instances.push_back(instance); }
    catch (...) { group.pop_back(); throw; }
    // The pair of appends is the publication boundary. Nothing below allocates.
    instance->setInstanceIndexPosition(static_cast<int>(instances.size() - 1));
    instance->setInstancePerModelIndexPosition(static_cast<int>(group.size() - 1));
    updateTriangleCount();
  };
  const auto remove = [this, find](const void* key, bool hide) {
    auto& instances = mModelInstCamData.micAssimpInstances;
    const auto it = find(key);
    if (it == instances.end() || it == instances.begin()) return;
    const auto instance = *it;
    const auto index = static_cast<int>(it - instances.begin());
    if (hide) {
      mScriptHiddenInstances.emplace(key, instance);
      instance->scriptInactive = true;
    }
    std::erase(mModelInstCamData.micAssimpInstancesPerModel.at(instance->getModel()->getModelFileName()), instance);
    instances.erase(it);
    // Legacy navigation still uses renderer indices. Never let a shifted index target another object.
    const auto remap = [index](const std::shared_ptr<AssimpInstance>& entry) {
      const auto target = entry->getInstanceSettings().isPathTargetInstance;
      if (target == index) {
        entry->setPathTargetInstanceId(-1);
        entry->setPathToTarget({});
        entry->setPathTargetTriIndex(-1);
      } else if (target > index) entry->setPathTargetInstanceId(target - 1);
    };
    for (const auto& entry : instances) remap(entry);
    for (const auto& [unused, entry] : mScriptHiddenInstances) remap(entry);
    auto& selected = mModelInstCamData.micSelectedInstance;
    selected = selected == index ? 0 : selected - (selected > index);
    assignInstanceIndices();
    updateTriangleCount();
  };
  const auto spawn = [this, publish](const std::shared_ptr<AssimpModel>& model, glm::vec3 location) -> std::optional<scripting::ScriptBinding> {
    if (!model || mModelInstCamData.micModelList.empty() || model == mModelInstCamData.micModelList.front()) return {};
    auto instance = std::make_shared<AssimpInstance>(model, location);
    auto binding = scripting::BindScriptInstance(instance, mModelInstCamData.micAudioManager, &mPhysX);
    publish(instance);
    return binding;
  };
  return {
      [this, spawn](std::string_view modelName, glm::vec3 location) { return spawn(getModel(std::string(modelName)), location); },
      [this, remove](const void* key) {
        remove(key, false);
        mScriptHiddenInstances.erase(key);
      },
      [this, remove, publish](const void* key, bool hide) {
        if (hide) remove(key, true);
        else if (const auto it = mScriptHiddenInstances.find(key); it != mScriptHiddenInstances.end()) {
          publish(it->second);
          it->second->scriptInactive = false;
          mScriptHiddenInstances.erase(it);
        }
      },
      [this](glm::vec3 origin, glm::vec3 direction, float distance, const void* key) -> std::optional<scripting::ScriptRayHit> {
        const auto hit = mPhysX.raycastSceneShapes(origin, direction, distance, static_cast<const AssimpInstance*>(key));
        if (!hit) return {};
        const auto id = mScriptRuntime.FindOwner(hit->instance.get());
        if (!id) return {};
        return scripting::ScriptRayHit{id, hit->position, hit->normal, hit->distance};
      },
      [this, find, publish](const void* key) -> std::optional<scripting::ScriptBinding> {
        const auto it = find(key);
        const auto hidden = mScriptHiddenInstances.find(key);
        const auto source = it != mModelInstCamData.micAssimpInstances.end() ? *it :
                            (hidden != mScriptHiddenInstances.end() ? hidden->second : nullptr);
        if (!source) return {};
        auto instance = std::make_shared<AssimpInstance>(source->getModel());
        auto settings = source->getInstanceSettings();
        settings.isSceneParentId.clear();
        settings.isNodeTreeName.clear(); // Renderer-owned behavior instances are not cloned.
        settings.isPathTargetInstance = -1;
        settings.isPathStartTriangleIndex = settings.isPathTargetTriangleIndex = -1;
        settings.isPathToTarget.clear();
        settings.isSpeed = settings.isAccel = glm::vec3(0);
        settings.isMoveKeyPressed = false;
        settings.isInstanceOnGround = false;
        settings.isCurrentGroundTriangleIndex = -1;
        settings.isNeighborGroundTriangles.clear();
        instance->setInstanceSettings(std::move(settings));
        auto binding = scripting::BindScriptInstance(instance, mModelInstCamData.micAudioManager, &mPhysX);
        publish(instance);
        return binding;
      },
      [this](glm::vec3 origin, glm::vec3 direction, float distance, scripting::LayerMask layers,
             const void* key) -> std::optional<scripting::ScriptRayHit> {
        const auto hit = mPhysX.raycastGameplayLayers(origin, direction, distance, layers, static_cast<const AssimpInstance*>(key));
        if (!hit) return {};
        const auto id = mScriptRuntime.FindOwner(hit->instance.get());
        return id ? std::optional(scripting::ScriptRayHit{id, hit->position, hit->normal, hit->distance}) : std::nullopt;
      },
      [this] { mPhysX.update(mModelInstCamData.micAssimpInstances, 0.0f, true, mRenderData.rdEnablePhysXGravity); },
      capturePlayPrefabs(),
      [this](const scripting::detail::PhysicsQuery& query, const scripting::ScriptPhysicsFilter& filter,
             const scripting::PhysicsQueryResolve& resolve) {
        return mPhysX.queryGameplay(query, filter, resolve);
      },
      [this] { return mPlayCameras.Id(); },
      [this](std::string_view name) { return mPlayCameras.Find(name); },
      [this] { return mPlayCameras.State(); },
      [this, find](const scripting::detail::CameraCommand& command, const void* key) {
        std::shared_ptr<AssimpInstance> target;
        if (key) {
          const auto it = find(key);
          if (it == mModelInstCamData.micAssimpInstances.end()) return false;
          target = *it;
        }
        return mPlayCameras.Apply(command, target);
      },
      [this](glm::vec3 world) { return mPlayCameras.WorldToScreen(world); },
      [this](glm::vec2 pixel) { return mPlayCameras.ScreenToWorldRay(pixel); },
      mProjectScripts.Directory(),
      [this](std::string_view name) { return mScriptScenes.contains(name); },
      [this](std::string_view name) { return prepareScriptScene(name); },
      [spawn, models = residentModelAssets(project)](std::string_view key, glm::vec3 location) -> std::optional<scripting::ScriptBinding> {
        const auto model = models.find(key);
        return model == models.end() ? std::nullopt : spawn(model->second, location);
      }, &mPlayGameUI, [this](std::string_view key) { return mGameUIRenderer.HasImage(key); },
      [this](glm::vec3 from, glm::vec3 to, float tolerance) {
        const auto& graph = mActivePlayLevels ? mActivePlayLevels->navigation : mScriptNavigation;
        return graph ? graph->FindPath(from, to, tolerance) : std::vector<glm::vec3>{};
      }, mScriptNavigation, [this](std::string_view name) { return beginScriptScenePreparation(name); }, true,
      [this](std::string_view id) {
        if (mRenderData.rdApplicationMode != appMode::play || !gameUIMouseAvailable() || mGameUIPointer.Captured() ||
            mGameUIPointerViewport.size.x <= 0 || mGameUIPointerViewport.size.y <= 0) return false;
        // A callback can show a panel immediately before asking for focus.
        const auto layout = game_ui::Layout(mPlayGameUI, mGameUIPointerViewport);
        return mGameUIFocus.Select(mPlayGameUI, layout, mGameUIPointerViewport, id);
      },
      [this]() -> std::string {
        if (!gameUIMouseAvailable()) return {};
        const auto* clipboard = glfwGetClipboardString(mRenderData.rdWindow);
        if (!clipboard) return {};
        std::size_t count = 0;
        while (count <= game_ui::MaxInputBytes && clipboard[count]) ++count;
        return count <= game_ui::MaxInputBytes ? std::string(clipboard, count) : std::string{};
      },
      [this](std::string_view selected) {
        if (!gameUIMouseAvailable()) return false;
        // GLFW reports a void clipboard write's failure via its thread-local error (e.g. clipboard lock).
        const std::string text(selected);
        glfwGetError(nullptr); // Discard any unrelated earlier error before checking this call.
        glfwSetClipboardString(mRenderData.rdWindow, text.c_str());
        return glfwGetError(nullptr) == GLFW_NO_ERROR;
      },
      [this](bool writing) -> std::optional<game_ui::Rect> {
        if (mRenderData.rdApplicationMode != appMode::play || mGameUIPointerViewport.Empty()) return {};
        if (writing && (mGameUICapturedButtons || mGameUIPointer.Captured() || !mGameUIDropdown.id.empty())) return {};
        return mGameUIPointerViewport;
      }};
}
