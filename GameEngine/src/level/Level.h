#pragma once

#include <cstdint>
#include <string>
#include <utility>

#include "../vulkan/ModelInstanceCamData.h"
#include "../editor/enums.h"

using AssimpLevelVector =
decltype(std::declval<ModelInstanceCamData&>().micLevels);

using AssimpLevelPtr = AssimpLevelVector::value_type;

struct Level {
    std::string name;
    std::uint64_t id = 0;
    FileType fileType;

    AssimpLevelPtr level{};
};