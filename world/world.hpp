#pragma once

#include "world/chunk.hpp"
#include "world/thread_pool.hpp"
#include "world/voxel_format.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>
#include <glm/glm.hpp>

namespace world {

struct ChunkGPUInfo {
    glm::vec4 aabbMin;
    glm::vec4 aabbMax;
    glm::uvec4 offsetCount;
};

class World {
public:
    World(int radiusChunksX, int radiusChunksZ);
    ~World();

    void generateTerrain();
    void rebuildDirtyMeshes();

    size_t totalChunkCount() const;
    size_t totalQuadCount() const;
    const ChunkMeshData& meshFor(const ChunkCoord& coord) const;

    const std::vector<Chunk>& chunks() const { return chunks_; }
    const std::vector<ChunkMeshData>& chunkMeshes() const { return meshes_; }
    uint32_t quadOffsetAtIndex(size_t i) const { return quadOffsets_[i]; }
    uint32_t getQuadOffset(const ChunkCoord& coord) const;

    std::vector<ChunkGPUInfo> getChunkGPUInfos() const;

private:
    void generateChunkTerrain(Chunk& chunk);
    void meshChunk(size_t index);
    void recomputeQuadOffsets();
    int indexOf(int gx, int gz) const { return gz * gridWidth_ + gx; }

    static int floorDiv(int a, int b);
    static int floorMod(int a, int b);
    uint8_t sampleWorldVoxel(int wx, int wy, int wz) const;

    int radiusX_ = 0;
    int radiusZ_ = 0;
    int gridWidth_ = 0;
    int gridDepth_ = 0;

    std::vector<Chunk> chunks_;
    std::vector<ChunkMeshData> meshes_;
    std::vector<uint32_t> quadOffsets_;
    uint32_t totalQuads_ = 0;

    std::unique_ptr<ThreadPool> pool_;
};

}
