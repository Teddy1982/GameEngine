#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include <glm/glm.hpp>

#include "../vulkan/VkRenderData.h"

namespace WallSlide {

    namespace detail {

        constexpr float epsilon = 1.0e-5f;
        constexpr float skin = 0.005f;
        constexpr int maxIterations = 5;

        struct Hit {
            bool found = false;
            float time = 1.0f;
            float penetration = 0.0f;
            glm::vec3 normal{ 0.0f };
        };

        glm::vec3 closestPointOnTriangle(
            const glm::vec3& p,
            const glm::vec3& a,
            const glm::vec3& b,
            const glm::vec3& c)
        {
            const glm::vec3 ab = b - a;
            const glm::vec3 ac = c - a;
            const glm::vec3 ap = p - a;

            const float d1 = glm::dot(ab, ap);
            const float d2 = glm::dot(ac, ap);
            if (d1 <= 0.0f && d2 <= 0.0f) {
                return a;
            }

            const glm::vec3 bp = p - b;
            const float d3 = glm::dot(ab, bp);
            const float d4 = glm::dot(ac, bp);
            if (d3 >= 0.0f && d4 <= d3) {
                return b;
            }

            const float vc = d1 * d4 - d3 * d2;
            if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) {
                return a + (d1 / (d1 - d3)) * ab;
            }

            const glm::vec3 cp = p - c;
            const float d5 = glm::dot(ab, cp);
            const float d6 = glm::dot(ac, cp);
            if (d6 >= 0.0f && d5 <= d6) {
                return c;
            }

            const float vb = d5 * d2 - d1 * d6;
            if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) {
                return a + (d2 / (d2 - d6)) * ac;
            }

            const float va = d3 * d6 - d5 * d4;
            if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
                return b + ((d4 - d3) / ((d4 - d3) + (d5 - d6))) * (c - b);
            }

            const float denom = 1.0f / (va + vb + vc);
            const float v = vb * denom;
            const float w = vc * denom;
            return a + ab * v + ac * w;
        }

        struct ClosestPair {
            glm::vec3 onAxis{ 0.0f };
            glm::vec3 onTriangle{ 0.0f };
            float distanceSquared = 0.0f;
        };

        inline ClosestPair closestSegmentTriangle(
            const glm::vec3& axisBottom,
            const glm::vec3& axisTop,
            const std::array<glm::vec3, 3>& triangle,
            const glm::vec3& faceNormal)
        {
            const glm::vec3& a = triangle[0];
            const glm::vec3& b = triangle[1];
            const glm::vec3& c = triangle[2];

            const glm::vec3 axis = axisTop - axisBottom;

            // Prüfen, ob die Achse durch die Dreiecksfläche läuft.
            const float planeDelta = glm::dot(axis, faceNormal);
            if (planeDelta != 0.0f) {
                const float t = glm::dot(a - axisBottom, faceNormal) / planeDelta;

                if (t >= 0.0f && t <= 1.0f) {
                    const glm::vec3 point = axisBottom + t * axis;
                    const glm::vec3 closest = closestPointOnTriangle(point, a, b, c);
                    const glm::vec3 offset = point - closest;

                    if (glm::dot(offset, offset) <= epsilon * epsilon) {
                        return { point, point, 0.0f };
                    }
                }
            }

            // Kandidaten an den beiden Enden der Kapselachse.
            const glm::vec3 bottomClosest =
                closestPointOnTriangle(axisBottom, a, b, c);
            const glm::vec3 bottomOffset = axisBottom - bottomClosest;

            ClosestPair best{
                axisBottom,
                bottomClosest,
                glm::dot(bottomOffset, bottomOffset)
            };

            const auto consider = [&](const glm::vec3& onAxis,
                const glm::vec3& onTriangle) {
                    const glm::vec3 offset = onAxis - onTriangle;
                    const float distanceSquared = glm::dot(offset, offset);

                    if (distanceSquared < best.distanceSquared) {
                        best = { onAxis, onTriangle, distanceSquared };
                    }
                };

            consider(axisTop, closestPointOnTriangle(axisTop, a, b, c));

            // Weil die Achse vertikal ist, liegt der beste Punkt auf jeder
            // Dreieckskante entweder an einer Y-Grenze, an einem Kantenende
            // oder am Minimum des horizontalen Abstands.
            for (std::size_t i = 0; i < triangle.size(); ++i) {
                const glm::vec3& edgeStart = triangle[i];
                const glm::vec3& edgeEnd = triangle[(i + 1) % triangle.size()];
                const glm::vec3 edge = edgeEnd - edgeStart;

                const auto considerEdgePoint = [&](float t) {
                    const glm::vec3 point = edgeStart + t * edge;
                    const glm::vec3 onAxis(
                        axisBottom.x,
                        std::clamp(point.y, axisBottom.y, axisTop.y),
                        axisBottom.z);

                    consider(onAxis, point);
                    };

                considerEdgePoint(0.0f);
                considerEdgePoint(1.0f);

                if (edge.y != 0.0f) {
                    considerEdgePoint(std::clamp(
                        (axisBottom.y - edgeStart.y) / edge.y, 0.0f, 1.0f));
                    considerEdgePoint(std::clamp(
                        (axisTop.y - edgeStart.y) / edge.y, 0.0f, 1.0f));
                }

                const glm::vec2 horizontalEdge(edge.x, edge.z);
                const float horizontalLengthSquared =
                    glm::dot(horizontalEdge, horizontalEdge);

                if (horizontalLengthSquared > 0.0f) {
                    const glm::vec2 toAxis(
                        axisBottom.x - edgeStart.x,
                        axisBottom.z - edgeStart.z);

                    considerEdgePoint(std::clamp(
                        glm::dot(toAxis, horizontalEdge) / horizontalLengthSquared,
                        0.0f, 1.0f));
                }
            }

            return best;
        }

        inline bool sweepCapsuleAgainstTriangle(
            const glm::vec3& start,
            const glm::vec3& displacement,
            float radius,
            float halfCylinderHeight,
            const std::array<glm::vec3, 3>& triangle,
            Hit& hit)
        {
            const glm::vec3 cross = glm::cross(
                triangle[1] - triangle[0],
                triangle[2] - triangle[0]);

            const float crossLength = glm::length(cross);
            if (crossLength <= epsilon) {
                return false;
            }

            const glm::vec3 faceNormal = cross / crossLength;
            const glm::vec3 axisOffset(0.0f, halfCylinderHeight, 0.0f);
            float t = 0.0f;

            for (int iteration = 0; iteration < 32; ++iteration) {
                const glm::vec3 center = start + t * displacement;
                const ClosestPair closest = closestSegmentTriangle(
                    center - axisOffset, center + axisOffset, triangle, faceNormal);

                const float distance = std::sqrt(closest.distanceSquared);
                glm::vec3 normal;
                float penetration = std::max(radius - distance, 0.0f);

                if (distance > epsilon) {
                    normal = (closest.onAxis - closest.onTriangle) / distance;
                }
                else {
                    // Bei einer Achse in der Dreiecksfläche hat der Abstand
                    // keine eindeutige Richtung. Die Ebenennormale übernimmt.
                    const float side = glm::dot(center - triangle[0], faceNormal);
                    normal = faceNormal;

                    if (side < -epsilon ||
                        (std::abs(side) <= epsilon &&
                            glm::dot(displacement, faceNormal) > 0.0f)) {
                        normal = -faceNormal;
                    }

                    const float axisExtent = halfCylinderHeight * std::abs(normal.y);
                    const float signedDistance = glm::dot(center - triangle[0], normal);
                    penetration = std::max(radius + axisExtent - signedDistance, 0.0f);
                }

                const float closingSpeed = -glm::dot(displacement, normal);

                if (distance <= radius + epsilon) {
                    // Tangentiale Bewegung und Wegbewegen bei bloßer Berührung erlauben.
                    if (penetration <= epsilon && closingSpeed <= epsilon) {
                        return false;
                    }

                    hit = { true, t, penetration, normal };
                    return true;
                }

                if (closingSpeed <= epsilon) {
                    return false;
                }

                t += (distance - radius) / closingSpeed;
                if (t > 1.0f) {
                    return false;
                }
            }

            return false;
        }

        inline glm::vec3 collideAndSlide(
            glm::vec3 position,
            glm::vec3 displacement,
            float radius,
            float halfCylinderHeight,
            const std::vector<std::array<glm::vec3, 3>>& triangles)
        {
            for (int iteration = 0; iteration < maxIterations; ++iteration) {
                Hit nearestHit;

                for (const auto& triangle : triangles) {
                    Hit candidate;

                    if (sweepCapsuleAgainstTriangle(
                        position, displacement, radius, halfCylinderHeight,
                        triangle, candidate) &&
                        (!nearestHit.found ||
                            candidate.time < nearestHit.time ||
                            (candidate.time == nearestHit.time &&
                                candidate.penetration > nearestHit.penetration))) {
                        nearestHit = candidate;
                    }
                }

                if (!nearestHit.found) {
                    return position + displacement;
                }

                position += displacement * nearestHit.time;
                position += nearestHit.normal * (nearestHit.penetration + skin);

                displacement *= 1.0f - nearestHit.time;

                const float intoSurface = glm::dot(displacement, nearestHit.normal);
                if (intoSurface < 0.0f) {
                    displacement -= intoSurface * nearestHit.normal;
                }
            }

            return position;
        }
    } // namespace detail

    inline glm::vec3 resolveCapsuleSlide(
        const glm::vec3& startCenter,
        const glm::vec3& displacement,
        const glm::vec2& radii,
        const std::vector<MeshTriangle>& worldTriangles)
    {
        if (!std::isfinite(radii.x) || !std::isfinite(radii.y)) {
            return startCenter;
        }

        const float radius = std::max(radii.x, 0.001f);
        const float halfCylinderHeight = 0.5f * std::max(radii.y, 0.0f);

        std::vector<std::array<glm::vec3, 3>> triangles;
        triangles.reserve(worldTriangles.size());

        for (const MeshTriangle& triangle : worldTriangles) {
            triangles.push_back({
                triangle.points[0],
                triangle.points[1],
                triangle.points[2]
                });
        }

        return detail::collideAndSlide(
            startCenter, displacement, radius, halfCylinderHeight, triangles);
    }

} // namespace WallSlide