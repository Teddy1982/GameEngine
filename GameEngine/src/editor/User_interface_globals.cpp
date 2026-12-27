#include "User_interface_globals.h"

#include <string>
#include <vector>

Controls gControls;
RebindContext rebindContext;

std::vector<std::pair<std::vector<std::string>, FileType>> fileDataTypes = {
	{{".prefab"},FileType::PREFAB },
	{{".h", ".hpp", ".cpp"},FileType::SCRIPT },
	{{".gltf",".glb",".obj",".fbx",".dae",".mdl",".md3",".pk3"},FileType::MODEL },
	{{".gltf",".glb",".obj",".fbx",".dae",".mdl",".md3",".pk3"},FileType::LEVEL },
	{{".bmp", ".png"},FileType::TEXTURE },
	{{".wav", ".mp3", ".ogg", ".flac"},FileType::AUDIO }
};

GameObjectHierarchy gameObjectHierarchy;
InspectorWindow inspectorWindow;
ProjectWindow projectWindow;
LevelHierarchy levelHierarchy;
UserInterface userInterface;