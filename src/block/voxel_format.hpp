#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace world {

constexpr int CHUNK_SIZE_X = 16;
constexpr int CHUNK_SIZE_Y = 16;
constexpr int CHUNK_SIZE_Z = 16;
constexpr int CHUNK_VOLUME = CHUNK_SIZE_X * CHUNK_SIZE_Y * CHUNK_SIZE_Z;
constexpr int WORLD_CHUNKS_Y = 24;
constexpr int WORLD_MAX_Y = WORLD_CHUNKS_Y * CHUNK_SIZE_Y;
constexpr int WORLD_SEA_LEVEL = 64;

enum class BlockType : uint8_t {
    Air = 0,
    Grass = 1,
    Dirt = 2,
    Stone = 3,
    Glowstone = 4,
    Sand = 5,
    Water = 6,
    Snow = 7
};

enum VoxelFlags : uint8_t {
    FLAG_NONE = 0u,
    FLAG_EMISSIVE = 1u << 6
};

constexpr uint8_t packVoxel(BlockType type, uint8_t flags = FLAG_NONE) {
    return static_cast<uint8_t>(
        (static_cast<uint8_t>(type) & 0x3Fu) | (flags & 0xC0u)
    );
}

constexpr BlockType unpackBlockType(uint8_t voxel) {
    return static_cast<BlockType>(voxel & 0x3Fu);
}

constexpr uint8_t unpackVoxelFlags(uint8_t voxel) {
    return static_cast<uint8_t>((voxel >> 6) & 0x03u);
}

constexpr uint16_t packLight(uint32_t r, uint32_t g, uint32_t b, uint32_t sky) {
    return static_cast<uint16_t>(
        (r & 0x0Fu)
        | ((g & 0x0Fu) << 4)
        | ((b & 0x0Fu) << 8)
        | ((sky & 0x0Fu) << 12)
    );
}

constexpr uint16_t LIGHT_FULL_SKY = packLight(0, 0, 0, 15);

using ChunkLightData = std::array<uint16_t, CHUNK_VOLUME>;

constexpr uint64_t packQuad(
    uint64_t x,
    uint64_t y,
    uint64_t z,
    uint64_t width,
    uint64_t height,
    uint64_t faceIndex,
    uint64_t blockId,
    uint64_t flags2Bit,
    uint64_t ao0,
    uint64_t ao1,
    uint64_t ao2,
    uint64_t ao3
) {
    const uint64_t w1 = (width > 0 ? width - 1 : 0) & 0x1Fu;
    const uint64_t h1 = (height > 0 ? height - 1 : 0) & 0x1Fu;

    const uint32_t lo = static_cast<uint32_t>(
        (x & 0x1Fu)
        | ((y & 0x1Fu) << 5)
        | ((z & 0x1Fu) << 10)
        | (w1 << 15)
        | (h1 << 20)
        | ((faceIndex & 0x07u) << 25)
    );

    const uint32_t hi = static_cast<uint32_t>(
        (blockId & 0x3Fu)
        | ((flags2Bit & 0x03u) << 6)
        | ((ao0 & 0x03u) << 8)
        | ((ao1 & 0x03u) << 10)
        | ((ao2 & 0x03u) << 12)
        | ((ao3 & 0x03u) << 14)
    );

    return static_cast<uint64_t>(lo) | (static_cast<uint64_t>(hi) << 32);
}

struct ChunkMeshData {
    std::vector<uint64_t> quads;
    uint32_t waterOffset = 0;
    uint32_t waterCount = 0;
    std::shared_ptr<const ChunkLightData> light;
    uint16_t uniformLight = LIGHT_FULL_SKY;
};

}
