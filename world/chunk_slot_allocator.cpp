#include "world/chunk_slot_allocator.hpp"

namespace world {

ChunkSlotAllocator::ChunkSlotAllocator(uint32_t capacity): capacity_(capacity) {
    freeSlots_.reserve(capacity);
    for (uint32_t i = 0; i < capacity; ++i) {
        freeSlots_.push_back(i);
    }
}

uint32_t ChunkSlotAllocator::acquire(const ChunkCoord& coord) {
    auto it = assigned_.find(coord);
    if (it != assigned_.end()) return it->second;
    if (freeSlots_.empty()) return INVALID_SLOT;
    const uint32_t slot = freeSlots_.back();
    freeSlots_.pop_back();
    assigned_[coord] = slot;
    return slot;
}

void ChunkSlotAllocator::release(const ChunkCoord& coord) {
    auto it = assigned_.find(coord);
    if (it == assigned_.end()) return;
    freeSlots_.push_back(it->second);
    assigned_.erase(it);
}

bool ChunkSlotAllocator::has(const ChunkCoord& coord) const {
    return assigned_.find(coord) != assigned_.end();
}

uint32_t ChunkSlotAllocator::slotFor(const ChunkCoord& coord) const {
    auto it = assigned_.find(coord);
    return it != assigned_.end() ? it->second : INVALID_SLOT;
}

}
