#pragma once
#include "world/chunk.hpp"
#include "block/voxel_format.hpp"
#include <glm/glm.hpp>
#include <cstdint>
#include <functional>

namespace world {

using WorldVoxelSampler = std::function<uint8_t(int wx, int wy, int wz)>;
using WorldLightSampler = std::function<uint16_t(int wx, int wy, int wz)>;

ChunkMeshData buildGreedyChunkMesh(const Chunk& chunk, const WorldVoxelSampler& sampler, const WorldLightSampler& lightSampler = nullptr);

}
