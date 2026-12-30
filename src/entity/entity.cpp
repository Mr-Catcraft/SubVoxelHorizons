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

namespace {

constexpr float kGravity          = 28.0f;
constexpr float kMaxSpeedWalk     = 5.0f;
constexpr float kMaxSpeedSprint   = 8.0f;
constexpr float kJumpSpeed        = 8.5f;
constexpr float kAccelGround      = 18.0f;
constexpr float kAccelAir         = 4.0f;
constexpr float kDampGround       = 12.0f;
constexpr float kDampAir          = 2.0f;

constexpr float kGravityWater      = 8.0f;
constexpr float kBuoyancyWater     = 5.5f;
constexpr float kDampVerticalWater = 6.0f;
constexpr float kMaxSpeedWater     = 2.8f;
constexpr float kMaxSpeedSurface   = 3.5f;
constexpr float kSwimUpSpeed       = 4.0f;
constexpr float kSwimAccel         = 15.0f;
constexpr float kAccelWater        = 8.0f;
constexpr float kDampWater         = 5.0f;

constexpr float kGhostSpeed       = 16.0f;
constexpr float kGhostAccel       = 14.0f;
constexpr float kGhostDamp        = 12.0f;

constexpr float kEps              = 0.001f;

bool isSolidBlock(BlockType bt) {
    return bt != BlockType::Air && bt != BlockType::Water;
}

bool collidesAABB(const World& world, const glm::vec3& pos) {
    const float feetY = pos.y - PlayerEntity::EyeHeight;
    const float headY = pos.y - PlayerEntity::EyeHeight + PlayerEntity::TotalHeight;
    const float halfW = PlayerEntity::HalfWidth;

    const int x0 = static_cast<int>(std::floor(pos.x - halfW));
    const int x1 = static_cast<int>(std::floor(pos.x + halfW - 1e-6f));
    const int y0 = static_cast<int>(std::floor(feetY));
    const int y1 = static_cast<int>(std::floor(headY - 1e-6f));
    const int z0 = static_cast<int>(std::floor(pos.z - halfW));
    const int z1 = static_cast<int>(std::floor(pos.z + halfW - 1e-6f));

    for (int y = y0; y <= y1; ++y) {
        for (int z = z0; z <= z1; ++z) {
            for (int x = x0; x <= x1; ++x) {
                if (isSolidBlock(world.getBlock(x, y, z))) return true;
            }
        }
    }
    return false;
}

bool aabbInWater(const World& world, const glm::vec3& pos) {
    const float feetY = pos.y - PlayerEntity::EyeHeight;
    const float headY = pos.y - PlayerEntity::EyeHeight + PlayerEntity::TotalHeight;
    const float halfW = PlayerEntity::HalfWidth;

    const int x0 = static_cast<int>(std::floor(pos.x - halfW));
    const int x1 = static_cast<int>(std::floor(pos.x + halfW - 1e-6f));
    const int y0 = static_cast<int>(std::floor(feetY));
    const int y1 = static_cast<int>(std::floor(headY - 1e-6f));
    const int z0 = static_cast<int>(std::floor(pos.z - halfW));
    const int z1 = static_cast<int>(std::floor(pos.z + halfW - 1e-6f));

    for (int y = y0; y <= y1; ++y) {
        for (int z = z0; z <= z1; ++z) {
            for (int x = x0; x <= x1; ++x) {
                if (world.getBlock(x, y, z) == BlockType::Water) return true;
            }
        }
    }
    return false;
}

void updatePlayerGhost(PlayerEntity& p, float dt) {
    const glm::vec3 wish = p.input.wishDir;
    const float wishLen = glm::length(wish);
    if (wishLen > 0.0001f) {
        const glm::vec3 dir = wish / wishLen;
        const float speed = p.input.sprint ? kGhostSpeed * 1.5f : kGhostSpeed;
        const glm::vec3 targetVel = dir * speed;
        const float alpha = 1.0f - std::exp(-kGhostAccel * dt);
        p.velocity += (targetVel - p.velocity) * alpha;
    } else {
        const float alpha = 1.0f - std::exp(-kGhostDamp * dt);
        p.velocity += (glm::vec3(0.0f) - p.velocity) * alpha;
    }
    p.position += p.velocity * dt;
    p.onGround = false;
}

void updatePlayerNormal(PlayerEntity& p, float dt, World& world) {
    if (p.inWater) {
        float netGravity = kGravityWater;
        if (p.headInWater) {
            netGravity -= kBuoyancyWater;
        } else {
            netGravity -= kBuoyancyWater * 0.5f;
        }
        p.velocity.y -= netGravity * dt;
        const float vDamp = 1.0f - std::exp(-kDampVerticalWater * dt);
        p.velocity.y -= p.velocity.y * vDamp;
    } else {
        p.velocity.y -= kGravity * dt;
    }

    const glm::vec3 wishH(p.input.wishDir.x, 0.0f, p.input.wishDir.z);
    const float wishLen = glm::length(wishH);

    float maxSpeed, accel, damp;
    if (p.headInWater) {
        maxSpeed = kMaxSpeedWater;
        accel = kAccelWater;
        damp = kDampWater;
    } else if (p.inWater) {
        maxSpeed = kMaxSpeedSurface;
        accel = kAccelWater;
        damp = kDampWater;
    } else {
        maxSpeed = p.input.sprint ? kMaxSpeedSprint : kMaxSpeedWalk;
        accel = p.onGround ? kAccelGround : kAccelAir;
        damp = p.onGround ? kDampGround : kDampAir;
    }

    if (wishLen > 0.0001f) {
        const glm::vec3 dirH = wishH / wishLen;
        const glm::vec3 targetVelH(dirH.x * maxSpeed, 0.0f, dirH.z * maxSpeed);
        glm::vec3 curVelH(p.velocity.x, 0.0f, p.velocity.z);
        const float alpha = 1.0f - std::exp(-accel * dt);
        curVelH += (targetVelH - curVelH) * alpha;
        p.velocity.x = curVelH.x;
        p.velocity.z = curVelH.z;
    } else {
        glm::vec3 curVelH(p.velocity.x, 0.0f, p.velocity.z);
        const float alpha = 1.0f - std::exp(-damp * dt);
        curVelH += (glm::vec3(0.0f) - curVelH) * alpha;
        p.velocity.x = curVelH.x;
        p.velocity.z = curVelH.z;
    }

    if (p.input.jump) {
        if (p.inWater) {
            if (p.velocity.y < kSwimUpSpeed) {
                const float alpha = 1.0f - std::exp(-kSwimAccel * dt);
                p.velocity.y += (kSwimUpSpeed - p.velocity.y) * alpha;
            }
        } else if (p.onGround) {
            p.velocity.y = kJumpSpeed;
        }
    }

    const glm::vec3 delta = p.velocity * dt;

    p.onGround = false;
    {
        glm::vec3 newPos = p.position;
        newPos.y += delta.y;
        if (!collidesAABB(world, newPos)) {
            p.position = newPos;
        } else {
            if (delta.y < 0.0f) {
                const int blockY = static_cast<int>(std::floor(newPos.y - PlayerEntity::EyeHeight));
                p.position.y = static_cast<float>(blockY + 1) + PlayerEntity::EyeHeight;
                p.velocity.y = 0.0f;
                p.onGround = true;
            } else {
                const int blockY = static_cast<int>(std::floor(newPos.y + (PlayerEntity::TotalHeight - PlayerEntity::EyeHeight)));
                p.position.y = static_cast<float>(blockY) - (PlayerEntity::TotalHeight - PlayerEntity::EyeHeight) - kEps;
                p.velocity.y = 0.0f;
            }
        }
    }

    {
        glm::vec3 newPos = p.position;
        newPos.x += delta.x;
        if (!collidesAABB(world, newPos)) {
            p.position = newPos;
        } else {
            if (delta.x > 0.0f) {
                const int blockX = static_cast<int>(std::floor(newPos.x + PlayerEntity::HalfWidth));
                p.position.x = static_cast<float>(blockX) - PlayerEntity::HalfWidth - kEps;
            } else {
                const int blockX = static_cast<int>(std::floor(newPos.x - PlayerEntity::HalfWidth));
                p.position.x = static_cast<float>(blockX + 1) + PlayerEntity::HalfWidth + kEps;
            }
            p.velocity.x = 0.0f;
        }
    }

    {
        glm::vec3 newPos = p.position;
        newPos.z += delta.z;
        if (!collidesAABB(world, newPos)) {
            p.position = newPos;
        } else {
            if (delta.z > 0.0f) {
                const int blockZ = static_cast<int>(std::floor(newPos.z + PlayerEntity::HalfWidth));
                p.position.z = static_cast<float>(blockZ) - PlayerEntity::HalfWidth - kEps;
            } else {
                const int blockZ = static_cast<int>(std::floor(newPos.z - PlayerEntity::HalfWidth));
                p.position.z = static_cast<float>(blockZ + 1) + PlayerEntity::HalfWidth + kEps;
            }
            p.velocity.z = 0.0f;
        }
    }
}

}

void PlayerEntity::update(float dt, World& world) {
    if (input.paused) {
        velocity = glm::vec3(0.0f);
        onGround = false;
        camera.pos = position;
        return;
    }

    if (movementMode != MovementMode::Ghost && collidesAABB(world, position)) {
        for (int i = 0; i < 256 && collidesAABB(world, position); ++i) {
            position.y += 1.0f;
        }
    }

    inWater = aabbInWater(world, position);
    headInWater = (world.getBlock(
        static_cast<int>(std::floor(position.x)),
        static_cast<int>(std::floor(position.y)),
        static_cast<int>(std::floor(position.z))) == BlockType::Water);

    if (movementMode == MovementMode::Ghost) {
        updatePlayerGhost(*this, dt);
    } else {
        updatePlayerNormal(*this, dt, world);
    }

    camera.pos = position;
}

}
