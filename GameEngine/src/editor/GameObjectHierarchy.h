#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "../gameobject/gameObject.h"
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
	}

	void addGameObject(GameObject gameObject);
	void removeModelObjects(const std::shared_ptr<AssimpModel>& model);
	void restoreModelObjects();

	std::size_t cloneGameObject(std::uint64_t sourceId, std::size_t count);
	void createFrame(bool allowEditing);

	std::vector<GameObject> gameObjects;

	bool isHighlighting = true;
	int selectedIndex = -1;

	std::uint64_t pendingCloneId = 0;

private:
	struct RemovedModelObject {
		std::weak_ptr<AssimpInstance> instance;
		GameObject object; // Metadata only; history owns the deleted instance.
		std::size_t index;
	};
	std::vector<RemovedModelObject> removedModelObjects;

	ModelInstanceCamData* modInstCamData = nullptr;

};