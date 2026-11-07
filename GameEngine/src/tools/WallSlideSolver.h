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

        bool sweepUnitSphereAgainstTriangle(
            const glm::vec3& start,
            const glm::vec3& delta,
            const std::array<glm::vec3, 3>& triangle,
            Hit& hit)
        {
            const glm::vec3 a = triangle[0];
            const glm::vec3 b = triangle[1];
            const glm::vec3 c = triangle[2];

            const glm::vec3 cross = glm::cross(b - a, c - a);
            const float crossLength = glm::length(cross);
            if (crossLength <= epsilon) {
                return false;
            }

            const glm::vec3 faceNormal = cross / crossLength;
            float t = 0.0f;

            for (int iteration = 0; iteration < 32; ++iteration) {
                const glm::vec3 center = start + delta * t;
                const glm::vec3 closest =
                    closestPointOnTriangle(center, a, b, c);

                const glm::vec3 separation = center - closest;
                const float distance = glm::length(separation);

                if (distance <= 1.0f + epsilon) {
                    glm::vec3 normal;

                    if (distance > epsilon) {
                        normal = separation / distance;
                    }
                    else {
                        normal = faceNormal;
                        if (glm::dot(delta, normal) > 0.0f) {
                            normal = -normal;
                        }
                    }

                    const float penetration = std::max(1.0f - distance, 0.0f);
                    const float movementIntoSurface = glm::dot(delta, normal);

                    // Berührung beim Wegbewegen ignorieren.
                    if (penetration <= epsilon && movementIntoSurface >= -epsilon) {
                        return false;
                    }

                    hit.found = true;
                    hit.time = t;
                    hit.penetration = penetration;
                    hit.normal = normal;
                    return true;
                }

                const glm::vec3 normal = separation / distance;
                const float closingSpeed = -glm::dot(delta, normal);

                if (closingSpeed <= epsilon) {
                    return false;
                }

                const float step = (distance - 1.0f) / closingSpeed;
                t += std::max(step, epsilon);

                if (t > 1.0f) {
                    return false;
                }
            }

            return false;
        }

        glm::vec3 collideAndSlide(
            const glm::vec3& position,
            const glm::vec3& velocity,
            const std::vector<std::array<glm::vec3, 3>>& triangles,
            int depth)
        {
            if (depth >= maxIterations ||
                glm::dot(velocity, velocity) <= epsilon * epsilon) {
                return position;
            }

            Hit nearestHit;

            for (const auto& triangle : triangles) {
                Hit candidate;
                if (sweepUnitSphereAgainstTriangle(
                    position, velocity, triangle, candidate) &&
                    (!nearestHit.found || candidate.time < nearestHit.time)) {
                    nearestHit = candidate;
                }
            }

            if (!nearestHit.found) {
                return position + velocity;
            }

            const float velocityLength = glm::length(velocity);
            const float safeTime =
                std::max(0.0f, nearestHit.time - skin / velocityLength);

            glm::vec3 newPosition = position + velocity * safeTime;
            newPosition += nearestHit.normal * (nearestHit.penetration + skin);

            const glm::vec3 remainingMovement =
                velocity * (1.0f - nearestHit.time);

            const float intoSurface =
                glm::dot(remainingMovement, nearestHit.normal);

            glm::vec3 slideMovement = remainingMovement;
            if (intoSurface < 0.0f) {
                slideMovement -= intoSurface * nearestHit.normal;
            }

            if (glm::dot(remainingMovement, remainingMovement) <= skin * skin) {
                return newPosition;
            }

            return collideAndSlide(
                newPosition, remainingMovement, triangles, depth + 1);
        }

    } // namespace detail

    // startCenter und displacement sind Weltkoordinaten.
    // radii sind die Halbausdehnungen des Kollisionsellipsoids.
    inline glm::vec3 resolveEllipsoidSlide(
        const glm::vec3& startCenter,
        const glm::vec3& displacement,
        const glm::vec3& radii,
        const std::vector<MeshTriangle>& worldTriangles)
    {
        const glm::vec3 safeRadii = glm::max(radii, glm::vec3(0.001f));

        // Ellipsoid in Einheitskugel umwandeln.
        const glm::vec3 start = startCenter / safeRadii;
        const glm::vec3 velocity = displacement / safeRadii;

        std::vector<std::array<glm::vec3, 3>> triangles;
        triangles.reserve(worldTriangles.size());

        for (const MeshTriangle& triangle : worldTriangles) {
            triangles.push_back({
                triangle.points[0] / safeRadii,
                triangle.points[1] / safeRadii,
                triangle.points[2] / safeRadii
                });
        }

        const glm::vec3 resolved =
            detail::collideAndSlide(start, velocity, triangles, 0);

        // Ergebnis zurück in Weltkoordinaten transformieren.
        return resolved * safeRadii;
    }

} // namespace WallSlide