#include "world/raycast.hpp"

#include <cmath>

namespace world {

RaycastResult raycastWorld(const World& world, glm::vec3 origin, glm::vec3 direction, float maxDistance) {
    RaycastResult result;

    const glm::vec3 dir = glm::normalize(direction);
    int x = static_cast<int>(std::floor(origin.x));
    int y = static_cast<int>(std::floor(origin.y));
    int z = static_cast<int>(std::floor(origin.z));

    const int stepX = dir.x > 0.0f ? 1 : (dir.x < 0.0f ? -1 : 0);
    const int stepY = dir.y > 0.0f ? 1 : (dir.y < 0.0f ? -1 : 0);
    const int stepZ = dir.z > 0.0f ? 1 : (dir.z < 0.0f ? -1 : 0);

    const float tDeltaX = dir.x != 0.0f ? std::abs(1.0f / dir.x) : 1e30f;
    const float tDeltaY = dir.y != 0.0f ? std::abs(1.0f / dir.y) : 1e30f;
    const float tDeltaZ = dir.z != 0.0f ? std::abs(1.0f / dir.z) : 1e30f;

    float tMaxX = dir.x > 0.0f ? (static_cast<float>(x) + 1.0f - origin.x) / dir.x: dir.x < 0.0f ? (static_cast<float>(x) - origin.x) / dir.x : 1e30f;
    float tMaxY = dir.y > 0.0f ? (static_cast<float>(y) + 1.0f - origin.y) / dir.y: dir.y < 0.0f ? (static_cast<float>(y) - origin.y) / dir.y : 1e30f;
    float tMaxZ = dir.z > 0.0f ? (static_cast<float>(z) + 1.0f - origin.z) / dir.z: dir.z < 0.0f ? (static_cast<float>(z) - origin.z) / dir.z : 1e30f;

    int nx = 0, ny = 0, nz = 0;
    float t = 0.0f;

    for (int i = 0; i < 512; ++i) {
        if (t > maxDistance) break;

        const BlockType type = world.getBlock(x, y, z);
        if (type != BlockType::Air && type != BlockType::Water) {
            result.hit = true;
            result.bx = x;
            result.by = y;
            result.bz = z;
            result.nx = nx;
            result.ny = ny;
            result.nz = nz;
            result.distance = t;
            return result;
        }

        if (tMaxX < tMaxY) {
            if (tMaxX < tMaxZ) {
                x += stepX; t = tMaxX; tMaxX += tDeltaX;
                nx = -stepX; ny = 0; nz = 0;
            } else {
                z += stepZ; t = tMaxZ; tMaxZ += tDeltaZ;
                nx = 0; ny = 0; nz = -stepZ;
            }
        } else {
            if (tMaxY < tMaxZ) {
                y += stepY; t = tMaxY; tMaxY += tDeltaY;
                nx = 0; ny = -stepY; nz = 0;
            } else {
                z += stepZ; t = tMaxZ; tMaxZ += tDeltaZ;
                nx = 0; ny = 0; nz = -stepZ;
            }
        }
    }

    return result;
}

}
