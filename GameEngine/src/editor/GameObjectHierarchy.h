#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <array>
#include <string>
#include <vector>
#include "../gameobject/gameObject.h"
#include "../tools/SceneObjectIds.h"
#include "../vulkan/ModelInstanceCamData.h"

class GameObjectHierarchy {
public:

	void setModelInstanceCamData(ModelInstanceCamData& data) {
		modInstCamData = &data;
	}

	void resetGameObjectHierarchy() {
		selectedIndex = -1;
		gameObjects.clear();
		removedModelObjects.clear();
		pendingCloneId = 0;
		prefabSourceId = 0;
		clickCandidate = 0;
	}

	void addGameObject(GameObject gameObject);
	void removeModelObjects(const std::shared_ptr<AssimpModel>& model);
	void restoreModelObjects();
	void retainRemovedInstance(const std::shared_ptr<AssimpInstance>& instance);

	std::size_t cloneGameObject(std::uint64_t sourceId, std::size_t count);
	void createFrame(bool allowEditing);
    std::uint64_t decodeDrag(const void* data, int size) const;
    std::shared_ptr<AssimpInstance> resolveDraggedObject(const void* data, int size) const;
    bool canSetParent(const AssimpInstance& child, std::string_view parent) const;
    bool setParent(const std::shared_ptr<AssimpInstance>& child, std::string_view parent);

	std::vector<GameObject> gameObjects;

	bool isHighlighting = true;
	int selectedIndex = -1;

	std::uint64_t pendingCloneId = 0;

private:
    std::uint64_t clickCandidate = 0;
    std::uint64_t prefabSourceId = 0;
    std::uint64_t prefabProjectRevision = 0;
    std::uint64_t prefabSceneRevision = 0;
    bool prefabIncludeChildren = false;
    std::array<char, 128> prefabFile{};
    bool prefabCreateFailed = false;
	struct RemovedModelObject {
		std::weak_ptr<AssimpInstance> instance;
		GameObject object; // Metadata only; history owns the deleted instance.
		std::size_t index;
	};
	std::vector<RemovedModelObject> removedModelObjects;

	ModelInstanceCamData* modInstCamData = nullptr;

};