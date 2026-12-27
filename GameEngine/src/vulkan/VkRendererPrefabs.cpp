#include "VkRenderer.h"

#include <algorithm>
#include <filesystem>
#include <map>
#include <utility>

#include "../editor/User_interface_globals.h"
#include "../model/AssimpSettingsContainer.h"
#include "../scripting/ScriptInstanceActor.h"
#include "../tools/Logger.h"
#include "../tools/PrefabAssets.h"

std::optional<VkRenderer::ResolvedPrefab> VkRenderer::resolvePrefab(std::string_view reference, const std::filesystem::path& project, bool loadMissingModel) {
    namespace fs = std::filesystem;

    auto asset = prefab::Read(project, reference);

    if (!asset) {
        Logger::log(1, "Prefab: Cannot read prefab file\n");
        return {};
    }

    const auto modelFile = prefab::ResolveAsset(project, asset->settings.isModelFile);

    if (!modelFile) {
        Logger::log(1, "Prefab: Cannot resolve model file\n");
        return {};
    }

    std::error_code ec;

    const auto canonicalModelFile = fs::canonical(*modelFile, ec);

    if (ec) {
        Logger::log(1, "Prefab: Invalid model file path\n");
        return {};
    }

    auto& settings = asset->settings;

    for (auto& [unused, source] : settings.isAudioSources) {
        if (source.file.empty()) continue;

        const auto file = prefab::ResolveAsset(project, source.file);

        if (!file) {
            Logger::log(1, "Prefab: Cannot resolve audio file\n");
            return {};
        }

        const auto relative = file->lexically_relative(
            fs::current_path()
        );

        const auto text = (relative.empty() ? *file : relative).generic_u8string();

        source.file.assign(text.begin(), text.end());
    }

    auto findLoadedModel = [&]() -> std::shared_ptr<AssimpModel> {
        for (const auto& item : mModelInstCamData.micModelList) {
            if (!item) continue;
            const auto path = item->getModelFileNamePath();
            if (path.empty()) continue;
            std::error_code pathError;
            const auto loaded = fs::canonical(
                fs::path(std::u8string(path.begin(), path.end())), pathError);

            if (!pathError && loaded == canonicalModelFile) {
                return item;
            }
        }

        return nullptr;
        };

    auto model = findLoadedModel();

    if (!model && loadMissingModel) {
        std::error_code relativeError;

        const auto relative = fs::relative(canonicalModelFile, fs::current_path(), relativeError);

        const auto modelPath = (
            relativeError || relative.empty()
            ? canonicalModelFile
            : relative
            ).generic_u8string();

        const std::string modelFileName(modelPath.begin(), modelPath.end()
        );

        Logger::log(1, "Prefab: Automatically loading model '%s'\n", modelFileName.c_str());

        if (!addModel(modelFileName, false, false)) {
            Logger::log(1, "Prefab: Model loading failed\n");
            return {};
        }

        model = findLoadedModel();
    }

    if (!model) {
        Logger::log(1, "Prefab: Model not found\n");
        return {};
    }

    const auto clips = model->getAnimClips().size();

    if (clips && (settings.isFirstAnimClipNr >= clips || settings.isSecondAnimClipNr >= clips)) {
        Logger::log(1, "Prefab: Invalid animation clip index\n");
        return {};
    }

    settings.isObjectName = std::move(asset->name);
    settings.isModelFile = model->getModelFileName();

    return ResolvedPrefab{
        std::move(model),
        std::move(settings)
    };
}

bool VkRenderer::createPrefab(const std::shared_ptr<AssimpInstance>& instance, std::string_view name,
    std::string_view reference, bool includeChildren) {
  const auto& scene = mModelInstCamData.micAssimpInstances;
  if (mRenderData.rdApplicationMode != appMode::edit || !instance || mProjectScripts.Name().empty() ||
      std::ranges::find(scene, instance) == scene.end()) return false;
  if (includeChildren) {
    // Project/scene revisions are checked by the dialog. Only live authored instances are exported.
    const auto tree = prefab::CaptureEditorTree(scene, *instance, [&](AssimpInstance& item) -> std::optional<prefab::Asset> {
      const auto row = std::ranges::find_if(gameObjectHierarchy.gameObjects,
          [&](const GameObject& object) { return object.instance.get() == &item; });
      if (row == gameObjectHierarchy.gameObjects.end()) return {};
      auto settings = prefabAssetSettings(item);
      if (!settings) return {};
      for (const auto& [unused, source] : settings->isAudioSources)
        if (!source.asset.empty() && !mModelInstCamData.micSoundAssets.contains(source.asset)) return {};
      return prefab::Asset{row->name, std::move(*settings)};
    });
    return tree && prefab::CreateTree(mProjectScripts.Directory(), reference, *tree);
  }
  const auto settings = prefabAssetSettings(*instance);
  return settings && prefab::Create(mProjectScripts.Directory(), reference, {std::string(name), *settings});
}

std::optional<InstanceSettings> VkRenderer::prefabAssetSettings(AssimpInstance& instance) {
  const auto project = mProjectScripts.Directory();
  const auto modelPath = instance.getModel()->getModelFileNamePath();
  auto model = prefab::MakeAssetReference(project, std::filesystem::path(std::u8string(modelPath.begin(), modelPath.end())));
  if (!model) return {};
  auto settings = instance.getInstanceSettings();
  settings.isModelFile = std::move(*model);
  for (auto& [unused, source] : settings.isAudioSources) {
    if (source.file.empty()) continue;
    auto audio = prefab::MakeAssetReference(project, std::filesystem::path(std::u8string(source.file.begin(), source.file.end())));
    if (!audio) return {};
    source.file = std::move(*audio);
  }
  for (auto& slot : settings.isScripting.components) if (slot.project.empty()) slot.project = mProjectScripts.Name();
  return settings;
}

bool VkRenderer::instantiateEditorPrefab(std::string_view reference, std::optional<glm::vec3> position) {
    const auto project = mProjectScripts.Directory();
    if (const auto tree = prefab::ReadTree(project, reference)) {
        auto& error = mModelInstCamData.micEditorPrefabStatus;
        auto staged = prefab::StageEditorTree(project, *tree, residentModelAssets(project), position, &error);
        if (!staged) return false;

        std::vector<GameObject> rows;
        std::map<std::string, std::pair<std::shared_ptr<AssimpModel>, std::size_t>> buckets;
        rows.reserve(staged->size());
        const auto treeRoot = staged->front()->getSceneObjectId();
        for (std::size_t i = 0; i < staged->size(); ++i) {
            const auto& instance = (*staged)[i];
            auto settings = instance->getInstanceSettings();
            settings.isPrefabLink = PrefabInstanceLink{mProjectScripts.Name(), std::string(reference), treeRoot, i, (*tree)[i].asset.name};
            instance->setInstanceSettings(settings);
            instance->setRotation(settings.isWorldRotation);
            for (const auto& [unused, source] : settings.isAudioSources)
                if (!source.asset.empty() && !mModelInstCamData.micSoundAssets.contains(source.asset)) {
                    error = "Missing scene audio asset: " + source.asset;
                    return false;
                }
            rows.push_back({settings.isObjectName, 0, FileType::MODEL, instance});
            auto& [model, count] = buckets[settings.isModelFile];
            // Renderer instance buckets are keyed by basename, not by project asset path.
            if (model && model != instance->getModel()) return false;
            model = instance->getModel();
            ++count;
        }

        auto& perModel = mModelInstCamData.micAssimpInstancesPerModel;
        for (const auto& [key, group] : buckets) {
            if (const auto found = perModel.find(key); found != perModel.end() &&
                std::ranges::any_of(found->second, [&](const auto& item) { return item->getModel() != group.first; }))
                return false;
        }

        // The entire group is valid. Publish parent-first at the existing render fence.
        finishEditorPoseEdit();
        auto& instances = mModelInstCamData.micAssimpInstances;
        const int previous = mModelInstCamData.micSelectedInstance;
        const auto rootIndex = static_cast<int>(instances.size());
        instances.reserve(instances.size() + rows.size());
        gameObjectHierarchy.gameObjects.reserve(gameObjectHierarchy.gameObjects.size() + rows.size());
        for (const auto& [key, group] : buckets) {
            auto& bucket = perModel[key];
            bucket.reserve(bucket.size() + group.second);
        }
        // Precompute bucket pointers before appending any instance (model names are returned by value).
        std::vector<std::vector<std::shared_ptr<AssimpInstance>>*> rowBuckets;
        rowBuckets.reserve(rows.size());
        for (const auto& row : rows) rowBuckets.push_back(&perModel.at(row.instance->getModel()->getModelFileName()));
        for (std::size_t i = 0; i < rows.size(); ++i) {
            instances.push_back(rows[i].instance);
            rowBuckets[i]->push_back(rows[i].instance);
            gameObjectHierarchy.addGameObject(std::move(rows[i]));
        }
        assignInstanceIndices();
        updateTriangleCount();
        mModelInstCamData.micSelectedInstance = rootIndex;
        gameObjectHierarchy.restoreModelObjects();
        mModelInstCamData.micSettingsContainer->applyNewMultiInstance(std::move(*staged), rootIndex, previous);
        setConfigDirtyFlag(true);
        return true;
    }

    const int previous = mModelInstCamData.micSelectedInstance;
    const int previousModel = mModelInstCamData.micSelectedModel;
    auto asset = resolvePrefab(reference, mProjectScripts.Directory(), !position);
    if (!asset) {
        mModelInstCamData.micSelectedInstance = previous;
        mModelInstCamData.micSelectedModel = previousModel;
        return false;
    }
    if (position) asset->settings.isWorldPosition = *position;
    asset->settings.isPrefabLink = PrefabInstanceLink{mProjectScripts.Name(), std::string(reference)};
    auto instance = addInstance(asset->model, false);
    if (!instance) {
        mModelInstCamData.micSelectedInstance = previous;
        mModelInstCamData.micSelectedModel = previousModel;
        return false;
    }

    const auto pos = instance->getInstanceIndexPosition();
    const auto index = instance->getInstancePerModelIndexPosition();
    const auto rotation = asset->settings.isWorldRotation;

    auto name = asset->settings.isObjectName;

    asset->settings.isInstanceIndexPosition = pos;
    asset->settings.isInstancePerModelIndexPosition = index;

    instance->setInstanceSettings(std::move(asset->settings));
    instance->setRotation(rotation);

    gameObjectHierarchy.addGameObject({std::move(name), 0, FileType::MODEL, instance});
    gameObjectHierarchy.selectedIndex = static_cast<int>(gameObjectHierarchy.gameObjects.size() - 1);

    mModelInstCamData.micSettingsContainer->applyNewInstance(instance, pos, previous);

    setConfigDirtyFlag(true);

    return true;
}

void VkRenderer::flushEditorPrefabLinkEdit() {
  using Edit = ModelInstanceCamData::PrefabLinkEdit;
  const auto request = std::exchange(mEditorPrefabLinkRequest, {});
  if (!request || mRenderData.rdApplicationMode != appMode::edit ||
      request->projectRevision != mProjectScripts.ProjectRevision() ||
      request->sceneRevision != mModelInstCamData.micSceneRevision) return;
  const auto instance = request->instance.lock();
  if (!instance || std::ranges::find(mModelInstCamData.micAssimpInstances, instance) ==
      mModelInstCamData.micAssimpInstances.end()) return;
  const auto before = instance->getInstanceSettings();
  if (before.isPrefabLink != std::optional(request->link)) return;
  if (request->link.IsTree()) {
    const auto members = prefab::LinkedEditorMembers(mModelInstCamData.micAssimpInstances, request->link);
    if (members.empty()) return;
    if (request->edit == Edit::ApplySettings) {
      if (request->link.project != mProjectScripts.Name()) return;
      const auto project = mProjectScripts.Directory();
      const auto resolve = [&](AssimpInstance& member) -> std::optional<prefab::Asset> {
        auto settings = prefabAssetSettings(member);
        if (!settings) return {};
        for (const auto& [unused, audio] : settings->isAudioSources)
          if (!audio.asset.empty() && !mModelInstCamData.micSoundAssets.contains(audio.asset)) return {};
        return prefab::Asset{settings->isObjectName, std::move(*settings)};
      };
      if (prefab::ApplyEditorTree(project, request->link, members, residentModelAssets(project), resolve))
        Logger::log(1, "Prefab: applied tree settings to '%s'\n", request->link.reference.c_str());
      else Logger::log(1, "Prefab: tree settings not applied; check the original hierarchy, models, audio and object references\n");
      return; // File edits are not part of scene Undo.
    }
    std::optional<std::vector<InstanceSettings>> reverted;
    const bool parenting = request->edit == Edit::RestoreTreeParents;
    if (request->edit == Edit::RevertSettings || parenting) {
      if (request->link.project != mProjectScripts.Name()) return;
      const auto project = mProjectScripts.Directory();
      if (const auto tree = prefab::ReadTree(project, request->link.reference)) {
        if (const auto source = prefab::StageEditorTree(project, *tree, residentModelAssets(project)))
          reverted = parenting ? prefab::RestoreEditorTreeParents(mModelInstCamData.micAssimpInstances, members, *source, request->link)
                                : prefab::RevertEditorTree(members, *source, request->link);
      }
      if (reverted && !parenting) for (const auto& settings : *reverted)
        for (const auto& [unused, audio] : settings.isAudioSources)
          if (!audio.asset.empty() && !mModelInstCamData.micSoundAssets.contains(audio.asset)) {
            Logger::log(1, "Prefab: missing named audio asset; tree not reverted\n");
            return;
          }
      if (!reverted) {
        Logger::log(1, "%s\n", parenting
            ? "Prefab: parenting not restored; check complete membership, source names/models and valid scene hierarchy"
            : "Prefab: tree not reverted; source, unique node names, resident models and original internal hierarchy must match");
        return;
      }
    }
    finishEditorPoseEdit();
    std::vector<AuthoredInstanceEdit> edits;
    edits.reserve(members.size());
    for (std::size_t i = 0; i < members.size(); ++i) {
      auto old = members[i]->getInstanceSettings();
      auto next = reverted ? std::move((*reverted)[i]) : old;
      if (!reverted) next.isPrefabLink.reset();
      if (parenting && next.isSceneParentId == old.isSceneParentId) continue;
      edits.push_back({members[i], std::move(old), std::move(next)});
    }
    if (edits.empty()) return;
    mModelInstCamData.micSettingsContainer->applyInstanceGroup(edits);
    for (auto& edit : edits) {
      const auto item = edit.instance.lock(); // members owns all edited objects until the commit ends.
      const auto rotation = edit.after.isWorldRotation;
      item->setInstanceSettings(std::move(edit.after));
      item->setRotation(rotation);
    }
    setConfigDirtyFlag(true);
    return;
  }
  if (request->edit == Edit::RestoreTreeParents) return;
  if (request->edit == Edit::ApplySettings) {
    if (request->link.project != mProjectScripts.Name()) return;
    const auto settings = prefabAssetSettings(*instance);
    const auto clips = instance->getModel()->getAnimClips().size();
    if (!settings || (clips && (settings->isFirstAnimClipNr >= clips || settings->isSecondAnimClipNr >= clips)) ||
        !prefab::ApplySettings(mProjectScripts.Directory(), request->link.reference, *settings)) {
      Logger::log(1, "Prefab: could not apply settings to '%s'; check the source, model and audio assets\n", request->link.reference.c_str());
    } else Logger::log(1, "Prefab: applied settings to '%s'\n", request->link.reference.c_str());
    return; // File edits are not part of scene Undo.
  }
  auto after = before;
  if (request->edit == Edit::Unpack) {
    after.isPrefabLink.reset();
  } else {
    if (request->link.project != mProjectScripts.Name()) return;
    const auto source = resolvePrefab(request->link.reference, mProjectScripts.Directory());
    if (!source || source->model != instance->getModel()) {
      Logger::log(1, "Prefab: cannot revert '%s'; the source and same resident model are required\n", request->link.reference.c_str());
      return;
    }
    after = prefab::RevertedInstance(before, source->settings);
  }
  mModelInstCamData.micSettingsContainer->applyEditInstanceSettings(instance, after, before);
  instance->setInstanceSettings(std::move(after));
  setConfigDirtyFlag(true);
}

VkRenderer::PlayPrefabFactory VkRenderer::capturePlayPrefabs() {
  // Capture bounded templates at Play entry. Deferred requests perform no file or Vulkan work.
  struct TreeTemplate {
    prefab::Tree tree;
    std::vector<std::shared_ptr<AssimpModel>> models;
    std::vector<std::map<std::string, std::string>> directAudio;
  };
  std::map<std::string, ResolvedPrefab, std::less<>> singles;
  std::map<std::string, TreeTemplate, std::less<>> trees;
  if (!mProjectScripts.Name().empty()) {
    namespace fs = std::filesystem;
    const auto project = mProjectScripts.Directory();
    const auto folder = prefab::Directory(project);
    const auto resident = residentModelAssets(project);
    std::error_code ec;
    std::size_t catalogNodes = 0;
    if (folder && fs::is_directory(*folder, ec)) {
      unsigned visited = 0;
      for (fs::recursive_directory_iterator it(*folder, ec), end; !ec && it != end && visited++ < 256; it.increment(ec)) {
        std::error_code typeError;
        if (it->is_directory(typeError)) {
          if (it.depth() >= 8 || fs::weakly_canonical(it->path(), typeError) != it->path() || typeError)
            it.disable_recursion_pending();
          continue;
        }
        if (it->path().extension() != ".prefab") continue;
        const auto ref = prefab::Reference(project, it->path());
        if (!ref) continue;
        if (auto tree = prefab::ReadTree(project, *ref)) {
          TreeTemplate candidate{std::move(*tree), {}, {}};
          bool valid = candidate.tree.size() <= 2048 - catalogNodes;
          for (const auto& node : candidate.tree) {
            if (!valid) break;
            const auto& settings = node.asset.settings;
            const auto model = prefab::FindResidentModel(project, resident, settings.isModelFile);
            if (!model) { valid = false; break; }
            const auto basename = model->getModelFileName();
            // Play rendering batches by basename even when the asset catalog uses exact paths.
            if (std::ranges::any_of(mModelInstCamData.micModelList, [&](const auto& other) {
                  return other != model && other->getModelFileName() == basename;
                })) { valid = false; break; }
            const auto clips = model->getAnimClips().size();
            if (clips && (settings.isFirstAnimClipNr >= clips || settings.isSecondAnimClipNr >= clips)) { valid = false; break; }
            candidate.models.push_back(model);
            auto& audio = candidate.directAudio.emplace_back();
            for (const auto& [name, source] : settings.isAudioSources) {
              if (!source.asset.empty() && !mModelInstCamData.micSoundAssets.contains(source.asset)) { valid = false; break; }
              if (source.file.empty()) continue;
              const auto path = prefab::ResolveAsset(project, source.file);
              if (!path) { valid = false; break; }
              const auto utf8 = path->generic_u8string();
              audio.emplace(name, std::string(utf8.begin(), utf8.end()));
            }
          }
          if (valid) {
            catalogNodes += candidate.tree.size();
            trees.emplace(*ref, std::move(candidate));
            continue;
          }
        } else if (auto asset = resolvePrefab(*ref, project)) {
          singles.emplace(*ref, std::move(*asset));
          continue;
        }
        Logger::log(1, "Prefab: skipping unavailable '%s'\n", ref->c_str());
      }
    }
  }
  return [this, singles = std::move(singles), trees = std::move(trees)](std::string_view name,
      std::optional<glm::vec3> position, std::optional<glm::vec3> rotation) -> std::optional<scripting::PreparedScriptPrefab> {
    PlayPrefabTree group;
    if (const auto tree = trees.find(name); tree != trees.end()) {
      const auto& asset = tree->second;
      const auto& root = asset.tree.front().asset.settings;
      const scripting::ScriptObjectTransform pose{position.value_or(root.isWorldPosition),
          rotation.value_or(root.isWorldRotation), root.isScale};
      const bool hasLinks = std::ranges::any_of(asset.tree, [](const auto& node) { return !node.objectLinks.empty(); });
      auto settings = hasLinks ? prefab::PrepareTree(asset.tree, pose) : prefab::ComposeTreeSettings(asset.tree, pose);
      if (!settings) return {};
      for (std::size_t i = 0; i < settings->size(); ++i) {
        auto& object = (*settings)[i];
        object.isModelFile = asset.models[i]->getModelFileName();
        for (const auto& [alias, file] : asset.directAudio[i]) object.isAudioSources.at(alias).file = file;
        group.nodes.push_back({asset.models[i], std::move(object)});
        group.parents.push_back(asset.tree[i].parent);
      }
    } else if (const auto asset = singles.find(name); asset != singles.end()) {
      auto settings = asset->second.settings;
      if (position) settings.isWorldPosition = *position;
      if (rotation) settings.isWorldRotation = *rotation;
      group.nodes.push_back({asset->second.model, std::move(settings)});
      group.parents.push_back(std::nullopt);
    } else return {};
    return preparePlayPrefabGroup(std::move(group));
  };
}

std::optional<scripting::PreparedScriptPrefab> VkRenderer::preparePlayPrefabGroup(PlayPrefabTree group) {
  struct Active {
    std::shared_ptr<AssimpInstance> instance;
    std::string bucket;
  };
  std::vector<Active> active;
  decltype(mScriptHiddenInstances) hidden;
  std::vector<scripting::ScriptBinding> bindings;
  bindings.reserve(group.nodes.size());
  for (std::size_t i = 0; i < group.nodes.size(); ++i) {
    auto& object = group.nodes[i];
    auto instance = std::make_shared<AssimpInstance>(object.model);
    const auto rotation = object.settings.isWorldRotation;
    const auto name = object.settings.isObjectName;
    auto referenceKey = std::move(object.settings.isSceneObjectId);
    object.settings.isSceneObjectId.clear();
    object.settings.isSceneParentId.clear(); // Runtime parenting is represented only by binding indices.
    instance->setInstanceSettings(std::move(object.settings));
    instance->setRotation(rotation);
    auto binding = scripting::BindScriptInstance(instance, mModelInstCamData.micAudioManager, &mPhysX, name);
    binding.initialParent = group.parents[i];
    binding.sceneObjectId = std::move(referenceKey);
    if (binding.gameplay.active) active.push_back({instance, object.model->getModelFileName()});
    else {
      instance->scriptInactive = true;
      hidden.emplace(instance.get(), instance);
    }
    bindings.push_back(std::move(binding));
  }
  auto root = std::move(bindings.front());
  bindings.erase(bindings.begin());
  return scripting::PreparedScriptPrefab{std::move(root), [this, active = std::move(active), hidden = std::move(hidden)]() mutable {
    auto& scene = mModelInstCamData.micAssimpInstances;
    auto& perModel = mModelInstCamData.micAssimpInstancesPerModel;
    scene.reserve(scene.size() + active.size());
    std::map<std::string, std::size_t> counts;
    for (const auto& object : active) ++counts[object.bucket];
    for (const auto& [key, count] : counts) {
      auto& bucket = perModel[key];
      bucket.reserve(bucket.size() + count);
    }
    // All allocations are complete; map nodes and shared pointers transfer without allocation.
    mScriptHiddenInstances.merge(hidden);
    for (const auto& object : active) {
      auto& bucket = perModel.at(object.bucket);
      object.instance->setInstanceIndexPosition(static_cast<int>(scene.size()));
      object.instance->setInstancePerModelIndexPosition(static_cast<int>(bucket.size()));
      scene.push_back(object.instance);
      bucket.push_back(object.instance);
    }
    updateTriangleCount();
  }, std::move(bindings)};
}
