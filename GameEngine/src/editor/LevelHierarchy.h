#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include "../level/level.h"
#include "../vulkan/ModelInstanceCamData.h"

class LevelHierarchy {
public:

	void setModelInstanceCamData(ModelInstanceCamData& data) {
		modInstCamData = &data;
	}

	void addLevel(Level level);

	void createFrame();

	void resetLevelHierarchy() {
		selectedIndex = -1;
		levels.clear();
	}

	std::vector<Level> levels;

	bool isHighlighting = true;
	int selectedIndex = -1;

	std::uint64_t pendingCloneId = 0;

private:

	ModelInstanceCamData* modInstCamData = nullptr;
};