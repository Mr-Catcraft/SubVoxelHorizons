#include "world/chunk.hpp"

namespace world {

Chunk::Chunk(int chunkX, int chunkY, int chunkZ): chunkX_(chunkX), chunkY_(chunkY), chunkZ_(chunkZ) {
    blocks_.fill(packVoxel(BlockType::Air));
}

int Chunk::chunkX() const {
    return chunkX_;
}

int Chunk::chunkY() const {
    return chunkY_;
}

int Chunk::chunkZ() const {
    return chunkZ_;
}

const std::array<uint8_t, CHUNK_VOLUME>& Chunk::rawData() const {
    return blocks_;
}

std::array<uint8_t, CHUNK_VOLUME>& Chunk::rawDataMutable() {
    return blocks_;
}

int Chunk::index(int x, int y, int z) {
    return x + CHUNK_SIZE_X * (z + CHUNK_SIZE_Z * y);
}

uint8_t Chunk::getRaw(int x, int y, int z) const {
    if (x < 0 || x >= CHUNK_SIZE_X || y < 0 || y >= CHUNK_SIZE_Y || z < 0 || z >= CHUNK_SIZE_Z) {
        return packVoxel(BlockType::Air);
    }
    return blocks_[index(x, y, z)];
}

void Chunk::setRaw(int x, int y, int z, uint8_t voxel) {
    if (x < 0 || x >= CHUNK_SIZE_X || y < 0 || y >= CHUNK_SIZE_Y || z < 0 || z >= CHUNK_SIZE_Z) {
        return;
    }
    blocks_[index(x, y, z)] = voxel;
}

BlockType Chunk::getBlock(int x, int y, int z) const {
    return unpackBlockType(getRaw(x, y, z));
}

void Chunk::setBlock(int x, int y, int z, BlockType type, uint8_t flags) {
    setRaw(x, y, z, packVoxel(type, flags));
}

}
