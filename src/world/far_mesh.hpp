#pragma once

#include "block/voxel_format.hpp"

#include <cstdint>
#include <vector>

namespace world {

struct FarMeshData {
    std::vector<uint64_t> quads;
    uint32_t solidCount = 0;
    uint32_t waterOffset = 0;
    uint32_t waterCount = 0;
};

uint64_t packFarQuad(
    uint32_t x, uint32_t y, uint32_t z,
    uint32_t width, uint32_t height,
    uint32_t faceIndex, uint32_t blockId, uint32_t flags);

FarMeshData buildFarColumnMesh(
    const uint16_t* gridHeights,
    const BlockType* gridTopBlocks,
    const BlockType* gridFillBlocks,
    int res,
    int step);

}
