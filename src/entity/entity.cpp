#include "entity/entity.hpp"
#include "world/world.hpp"

#include <algorithm>
#include <cmath>

namespace world {

namespace {
constexpr float kItemGravity  = 25.0f;
constexpr float kItemDampGnd  = 0.70f;
constexpr float kItemLifeTime = 300.0f;
constexpr float kItemHalfSize = 0.125f;
}

void ItemEntity::update(float dt, World& world) {
    age += dt;

    if (age > kItemLifeTime) { alive = false; return; }

    velocity.y -= kItemGravity * dt;

    glm::vec3 next = position + velocity * dt;

    const int bx = static_cast<int>(std::floor(next.x));
    const int bz = static_cast<int>(std::floor(next.z));
    const int byBelow = static_cast<int>(std::floor(next.y)) - 1;

    const BlockType below = world.getBlock(bx, byBelow, bz);
    const bool solidBelow = below != BlockType::Air && below != BlockType::Water;

    const float floorY = static_cast<float>(byBelow + 1) + kItemHalfSize;
    if (solidBelow && next.y < floorY) {
        next.y = floorY;
        velocity.y = 0.0f;
        velocity.x *= kItemDampGnd;
        velocity.z *= kItemDampGnd;
    }

    if (std::abs(velocity.x) < 0.01f) velocity.x = 0.0f;
    if (std::abs(velocity.z) < 0.01f) velocity.z = 0.0f;

    position = next;
}

void PlayerEntity::update(float, World&) {
    camera.pos = position;
}

}
