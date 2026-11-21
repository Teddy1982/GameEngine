#include <memory>
#include <cmath>

#include <glm/glm.hpp>

#include "../vulkan/VkRenderData.h"

class CapsuleModel {
public:
    static VkLineMesh createCapsuleLineMesh(
        const glm::vec3& center,
        const glm::vec2& dimensions,
        const glm::ivec2& segments,
        const glm::vec3& color);
};
