#include "block/inventory.hpp"

#include <algorithm>

namespace world {

uint16_t Inventory::addItem(ItemId id, uint16_t count) {
    if (id == ItemId::None || count == 0) return count;

    const uint16_t limit = stackLimit(itemDef(id).rarity);
    uint16_t remaining = count;

    for (auto& s : slots_) {
        if (s.id != id) continue;
        if (s.count >= limit) continue;
        const uint16_t space = limit - s.count;
        const uint16_t toAdd = std::min<uint16_t>(space, remaining);
        s.count = static_cast<uint8_t>(s.count + toAdd);
        remaining -= toAdd;
        if (remaining == 0) { ++revision_; return 0; }
    }

    for (auto& s : slots_) {
        if (!s.empty()) continue;
        const uint16_t toAdd = std::min<uint16_t>(limit, remaining);
        s.id = id;
        s.count = static_cast<uint8_t>(toAdd);
        remaining -= toAdd;
        if (remaining == 0) { ++revision_; return 0; }
    }

    ++revision_;
    return remaining;
}

uint16_t Inventory::removeItem(ItemId id, uint16_t count) {
    if (id == ItemId::None || count == 0) return 0;

    uint16_t remaining = count;
    for (auto& s : slots_) {
        if (s.id != id || s.count == 0) continue;
        const uint16_t toRemove = std::min<uint16_t>(s.count, remaining);
        s.count = static_cast<uint8_t>(s.count - toRemove);
        if (s.count == 0) s.id = ItemId::None;
        remaining -= toRemove;
        if (remaining == 0) break;
    }

    ++revision_;
    return count - remaining;
}

uint16_t Inventory::removeFromSlot(size_t slot, uint16_t count) {
    if (slot >= TotalSize || count == 0) return 0;
    auto& s = slots_[slot];
    if (s.empty()) return 0;
    const uint16_t toRemove = std::min<uint16_t>(s.count, count);
    s.count = static_cast<uint8_t>(s.count - toRemove);
    if (s.count == 0) s.id = ItemId::None;
    ++revision_;
    return toRemove;
}

void Inventory::clear() {
    for (auto& s : slots_) s = {};
    selectedHotbarSlot_ = 0;
    ++revision_;
}

void Inventory::setSelectedHotbarSlot(int slot) noexcept {
    if (slot < 0 || slot >= static_cast<int>(HotbarSize)) return;
    if (selectedHotbarSlot_ == slot) return;
    selectedHotbarSlot_ = slot;
    ++revision_;
}

bool Inventory::isEmpty() const noexcept {
    for (const auto& s : slots_) if (!s.empty()) return false;
    return true;
}

}
