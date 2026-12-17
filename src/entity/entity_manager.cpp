#include "entity/entity_manager.hpp"
#include "world/world.hpp"

#include <algorithm>
#include <stdexcept>

namespace world {

EntityManager::EntityManager() = default;
EntityManager::~EntityManager() = default;

PlayerEntity& EntityManager::createPlayer() {
    if (player_) throw std::runtime_error("Player already exists");
    auto p = std::make_unique<PlayerEntity>();
    p->id = nextId_++;
    p->position = glm::vec3(0.0f, 80.0f, 0.0f);
    p->camera.pos = p->position;
    player_ = p.get();
    entities_.push_back(std::move(p));
    return *player_;
}

ItemEntity& EntityManager::spawnItem(const glm::vec3& position, const ItemStack& stack, const glm::vec3& velocity) {
    auto e = std::make_unique<ItemEntity>();
    e->id = nextId_++;
    e->position = position;
    e->velocity = velocity;
    e->stack = stack;
    ItemEntity& ref = *e;
    entities_.push_back(std::move(e));
    return ref;
}

void EntityManager::update(float dt, World& world) {
    for (auto& e : entities_) {
        if (e->alive) e->update(dt, world);
    }

    if (player_ && player_->alive) {
        const float rangeSq = PickupRange * PickupRange;
        for (auto& e : entities_) {
            if (!e->alive || e->type() != EntityType::Item) continue;
            auto* item = static_cast<ItemEntity*>(e.get());
            if (item->stack.empty()) continue;

            const glm::vec3 d = item->position - player_->position;
            if (glm::dot(d, d) <= rangeSq) {
                const uint16_t leftover = player_->inventory.addItem(item->stack.id, item->stack.count);
                if (leftover == 0) {
                    item->alive = false;
                } else if (leftover < item->stack.count) {
                    item->stack.count = static_cast<uint8_t>(leftover);
                }
            }
        }
    }

    cleanup();
}

void EntityManager::cleanup() {
    if (player_ && !player_->alive) {
        player_ = nullptr;
    }
    entities_.erase(
        std::remove_if(entities_.begin(), entities_.end(), [](const std::unique_ptr<Entity>& e) { return !e->alive; }),
        entities_.end());
}

}
