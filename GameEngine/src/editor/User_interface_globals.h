#pragma once

#include "../Editor/GameObjectHierarchy.h"
#include "../Editor/Inspector.h"
#include "../Editor/Project.h"
#include "../editor/LevelHierarchy.h"
#include "../tools/Controls.h"

extern Controls gControls;
extern RebindContext rebindContext;

extern std::vector<std::pair<std::vector<std::string>, FileType>> fileDataTypes;

extern GameObjectHierarchy gameObjectHierarchy;
extern InspectorWindow inspectorWindow;
extern ProjectWindow projectWindow;
extern LevelHierarchy levelHierarchy;