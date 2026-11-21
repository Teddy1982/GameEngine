#include "CapsuleModel.h"

#include <cmath>
#include <vector>

VkLineMesh CapsuleModel::createCapsuleLineMesh(
    const glm::vec3& center,
    const glm::vec2& dimensions,
    const glm::ivec2& segments,
    const glm::vec3& color)
{
    VkLineMesh mesh;

    const float radius = dimensions.x;
    const float cylinderHeight = dimensions.y;

    if (!std::isfinite(radius) || radius <= 0.0f ||
        !std::isfinite(cylinderHeight) || cylinderHeight < 0.0f ||
        segments.x < 1 || segments.y < 3) {
        return mesh;
    }

    const float halfHeight = 0.5f * cylinderHeight;

    // Hier folgt dein bisheriger Code für Winkel und Ringe.

    constexpr float pi = 3.14159265358979323846f;
    const float latitudeStep =
        (pi * 0.5f) / static_cast<float>(segments.x);
    const float longitudeStep =
        (2.0f * pi) / static_cast<float>(segments.y);

    struct Ring {
        float y;
        float radius;
    };

    // Profil von unten nach oben. Die Pole werden separat verbunden.
    std::vector<Ring> rings;

    for (int lat = 1; lat < segments.x; ++lat) {
        const float angle = -pi * 0.5f + latitudeStep * lat;
        rings.push_back({
            -halfHeight + radius * std::sin(angle),
            radius * std::cos(angle)
            });
    }

    // Übergangsringe zwischen den Halbkugeln und dem Zylinder.
    rings.push_back({ -halfHeight, radius });

    if (cylinderHeight > 0.0f) {
        rings.push_back({ halfHeight, radius });
    }

    for (int lat = 1; lat < segments.x; ++lat) {
        const float angle = latitudeStep * lat;
        rings.push_back({
            halfHeight + radius * std::sin(angle),
            radius * std::cos(angle)
            });
    }

    const auto addLine = [&](const glm::vec3& a, const glm::vec3& b) {
        VkLineVertex vertex{};
        vertex.color = color;

        vertex.position = glm::vec4(a, 1.0f);
        mesh.vertices.push_back(vertex);

        vertex.position = glm::vec4(b, 1.0f);
        mesh.vertices.push_back(vertex);
        };

    const float halfTotalHeight = halfHeight + radius;
    const glm::vec3 poleOffset(0.0f, halfTotalHeight, 0.0f);

    const glm::vec3 bottomPole = center - poleOffset;
    const glm::vec3 topPole = center + poleOffset;

    for (int lon = 0; lon < segments.y; ++lon) {
        const float angle = longitudeStep * lon;
        const float nextAngle =
            longitudeStep * ((lon + 1) % segments.y);

        const glm::vec3 direction(
            std::cos(angle), 0.0f, std::sin(angle));
        const glm::vec3 nextDirection(
            std::cos(nextAngle), 0.0f, std::sin(nextAngle));

        glm::vec3 previous = bottomPole;

        for (const Ring& ring : rings) {
            const glm::vec3 ringCenter =
                center + glm::vec3(0.0f, ring.y, 0.0f);
            const glm::vec3 current =
                ringCenter + direction * ring.radius;
            const glm::vec3 next =
                ringCenter + nextDirection * ring.radius;

            addLine(current, next);      // Umfang des Rings
            addLine(previous, current);  // Verbindung in Längsrichtung
            previous = current;
        }

        addLine(previous, topPole);
    }

    return mesh;
}