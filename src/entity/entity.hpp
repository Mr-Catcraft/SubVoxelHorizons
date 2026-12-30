#pragma once

#include "app/camera.hpp"
#include "block/inventory.hpp"
#include "block/item.hpp"

#include <cstdint>
#include <glm/glm.hpp>

namespace world {

class World;

enum class EntityType : uint8_t {
    Player,
    Item,
};

enum class MovementMode : uint8_t {
    Normal,
    Ghost,
};

struct PlayerInput {
    glm::vec3 wishDir{0.0f};
    bool jump = false;
    bool sprint = false;
    bool paused = false;
};

class Entity {
public:
    virtual ~Entity() = default;

    virtual EntityType type() const noexcept = 0;
    virtual void onCreate(World&) {}
    virtual void update(float dt, World& world) = 0;
    virtual void onDestroy(World&) {}

    uint64_t  id = 0;
    glm::vec3 position{0.0f};
    glm::vec3 velocity{0.0f};
    bool      alive = true;
};

class ItemEntity final : public Entity {
public:
    EntityType type() const noexcept override { return EntityType::Item; }
    void update(float dt, World& world) override;

    ItemStack stack;
    float age = 0.0f;
};

class PlayerEntity final : public Entity {
public:
    EntityType type() const noexcept override { return EntityType::Player; }
    void update(float dt, World& world) override;

    app::Camera camera;
    Inventory   inventory;
    float health    = 100.0f;
    float maxHealth = 100.0f;

    MovementMode movementMode = MovementMode::Normal;
    bool onGround = false;
    bool inWater = false;
    bool headInWater = false;
    PlayerInput input;

    static constexpr float EyeHeight   = 1.62f;
    static constexpr float TotalHeight = 1.80f;
    static constexpr float HalfWidth   = 0.30f;
};

}
