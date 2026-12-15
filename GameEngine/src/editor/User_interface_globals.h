#pragma once

#include "GameObjectHierarchy.h"
#include "Inspector.h"
#include "Project.h"
#include "LevelHierarchy.h"
#include "../vulkan/UserInterface.h"
#include "../tools/Controls.h"

extern Controls gControls;
extern RebindContext rebindContext;

extern std::vector<std::pair<std::vector<std::string>, FileType>> fileDataTypes;

extern GameObjectHierarchy gameObjectHierarchy;
extern InspectorWindow inspectorWindow;
extern ProjectWindow projectWindow;
extern LevelHierarchy levelHierarchy;
extern UserInterface userInterface;