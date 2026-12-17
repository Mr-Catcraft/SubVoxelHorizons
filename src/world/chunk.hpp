#pragma once

#include "block/voxel_format.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace world {

struct ChunkCoord {
    int x = 0;
    int y = 0;
    int z = 0;

    bool operator==(const ChunkCoord& o) const noexcept {
        return x == o.x && y == o.y && z == o.z;
    }
    bool operator!=(const ChunkCoord& o) const noexcept {
        return !(*this == o);
    }
};

struct ChunkCoordHash {
    std::size_t operator()(const ChunkCoord& c) const noexcept {
        std::size_t h = static_cast<std::size_t>(static_cast<uint32_t>(c.x)) * 73856093u;
        h ^= static_cast<std::size_t>(static_cast<uint32_t>(c.y)) * 19349663u;
        h ^= static_cast<std::size_t>(static_cast<uint32_t>(c.z)) * 83492791u;
        return h;
    }
};

class Chunk {
public:
    Chunk(int chunkX = 0, int chunkY = 0, int chunkZ = 0);

    uint8_t getRaw(int x, int y, int z) const;
    void setRaw(int x, int y, int z, uint8_t voxel);

    BlockType getBlock(int x, int y, int z) const;
    void setBlock(int x, int y, int z, BlockType type, uint8_t flags = FLAG_NONE);

    int chunkX() const;
    int chunkY() const;
    int chunkZ() const;

    const std::array<uint8_t, CHUNK_VOLUME>& rawData() const;
    std::array<uint8_t, CHUNK_VOLUME>& rawDataMutable();

private:
    int chunkX_ = 0;
    int chunkY_ = 0;
    int chunkZ_ = 0;
    std::array<uint8_t, CHUNK_VOLUME> blocks_{};

    static int index(int x, int y, int z);
};

}
