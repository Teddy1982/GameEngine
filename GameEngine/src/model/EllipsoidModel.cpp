#include "EllipsoidModel.h"

VkLineMesh EllipsoidModel::createEllipsoidLineMesh(
    const glm::vec3& center,
    const glm::vec3& radii,
    const glm::vec3& color,
    int latitudeSegments,
    int longitudeSegments)
{
    VkLineMesh mesh;

    constexpr float pi = 3.14159265358979323846f;

    auto addLine = [&](const glm::vec3& a, const glm::vec3& b) {
        VkLineVertex va{};
        va.position = glm::vec4(a, 1.0f);
        va.color = color;
        mesh.vertices.push_back(va);

        VkLineVertex vb{};
        vb.position = glm::vec4(b, 1.0f);
        vb.color = color;
        mesh.vertices.push_back(vb);
        };

    // Breitenkreise; die Pole selbst werden ausgelassen.
    for (int lat = 1; lat < latitudeSegments; ++lat) {
        const float latitude =
            -pi * 0.5f + pi * static_cast<float>(lat) /
            static_cast<float>(latitudeSegments);

        for (int lon = 0; lon < longitudeSegments; ++lon) {
            const float longitude0 =
                2.0f * pi * static_cast<float>(lon) /
                static_cast<float>(longitudeSegments);

            const float longitude1 =
                2.0f * pi * static_cast<float>(lon + 1) /
                static_cast<float>(longitudeSegments);

            addLine(
                pointOnEllipsoid(center, radii, latitude, longitude0),
                pointOnEllipsoid(center, radii, latitude, longitude1));
        }
    }

    // Längenkreise von Pol zu Pol.
    for (int lon = 0; lon < longitudeSegments; ++lon) {
        const float longitude =
            2.0f * pi * static_cast<float>(lon) /
            static_cast<float>(longitudeSegments);

        for (int lat = 0; lat < latitudeSegments; ++lat) {
            const float latitude0 =
                -pi * 0.5f + pi * static_cast<float>(lat) /
                static_cast<float>(latitudeSegments);

            const float latitude1 =
                -pi * 0.5f + pi * static_cast<float>(lat + 1) /
                static_cast<float>(latitudeSegments);

            addLine(
                pointOnEllipsoid(center, radii, latitude0, longitude),
                pointOnEllipsoid(center, radii, latitude1, longitude));
        }
    }

    return mesh;
}

glm::vec3 EllipsoidModel::pointOnEllipsoid(const glm::vec3& center, const glm::vec3& radii, float latitude, float longitude)
{
    return center + glm::vec3(
        radii.x * std::cos(latitude) * std::cos(longitude),
        radii.y * std::sin(latitude),
        radii.z * std::cos(latitude) * std::sin(longitude));
}
