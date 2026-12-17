#pragma once

#include "entity/entity.hpp"

#include <cstdint>
#include <memory>
#include <vector>

namespace world {

class EntityManager {
public:
    EntityManager();
    ~EntityManager();

    EntityManager(const EntityManager&) = delete;
    EntityManager& operator=(const EntityManager&) = delete;

    PlayerEntity& createPlayer();

    ItemEntity& spawnItem(const glm::vec3& position, const ItemStack& stack, const glm::vec3& velocity = {});

    void update(float dt, World& world);

    void cleanup();

    PlayerEntity*       player()       noexcept { return player_; }
    const PlayerEntity* player() const noexcept { return player_; }

    const std::vector<std::unique_ptr<Entity>>& entities() const noexcept { return entities_; }

    static constexpr float PickupRange = 2.5f;

private:
    std::vector<std::unique_ptr<Entity>> entities_;
    PlayerEntity* player_ = nullptr;
    uint64_t nextId_ = 1;
};

}
