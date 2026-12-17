#pragma once

#include "world/world.hpp"

#include <glm/glm.hpp>

namespace world {

struct RaycastResult {
    bool hit = false;
    int bx = 0;
    int by = 0;
    int bz = 0;
    int nx = 0;
    int ny = 0;
    int nz = 0;
    float distance = 0.0f;
};

RaycastResult raycastWorld(const World& world, glm::vec3 origin, glm::vec3 direction, float maxDistance);

}
