#pragma once

#include "world/chunk.hpp"

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace world {

class ChunkSlotAllocator {
public:
    static constexpr uint32_t INVALID_SLOT = 0xFFFFFFFFu;

    explicit ChunkSlotAllocator(uint32_t capacity);

    uint32_t acquire(const ChunkCoord& coord);
    void release(const ChunkCoord& coord);
    bool has(const ChunkCoord& coord) const;
    uint32_t slotFor(const ChunkCoord& coord) const;

    uint32_t capacity() const { return capacity_; }
    uint32_t used() const { return capacity_ - static_cast<uint32_t>(freeSlots_.size()); }

private:
    uint32_t capacity_;
    std::vector<uint32_t> freeSlots_;
    std::unordered_map<ChunkCoord, uint32_t, ChunkCoordHash> assigned_;
};

}
