#include <memory>
#include <cmath>

#include <glm/glm.hpp>

#include "../vulkan/VkRenderData.h"

class EllipsoidModel {
public:
    VkLineMesh createEllipsoidLineMesh(
        const glm::vec3& center,
        const glm::vec3& radii,
        const glm::vec3& color,
        int latitudeSegments = 12,
        int longitudeSegments = 24);

    glm::vec3 pointOnEllipsoid(const glm::vec3& center, const glm::vec3& radii, float latitude, float longitude);
};
