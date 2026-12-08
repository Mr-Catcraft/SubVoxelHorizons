#pragma once

#include "world/chunk.hpp"
#include "world/thread_pool.hpp"
#include "world/voxel_format.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>
#include <glm/glm.hpp>

namespace world {

struct ChunkGPUInfo {
    glm::vec4 aabbMin;
    glm::vec4 aabbMax;
    glm::uvec4 offsetCount;
};

struct ChunkMeshUpdate {
    uint32_t chunkIndex = 0;
    ChunkCoord coord{};
    ChunkMeshData mesh;
};

class World {
public:
    static constexpr uint32_t QUAD_SLOT_CAPACITY = 4096;

    World(int radiusChunksX, int radiusChunksZ);
    ~World();

    void generateTerrain();
    void rebuildDirtyMeshes();

    bool setBlock(int wx, int wy, int wz, BlockType type, uint8_t flags = FLAG_NONE);
    BlockType getBlock(int wx, int wy, int wz) const;

    void remeshDirtyChunks();
    const std::vector<ChunkMeshUpdate>& pendingUpdates() const { return pendingUpdates_; }
    void clearPendingUpdates() { pendingUpdates_.clear(); }

    size_t totalChunkCount() const;
    size_t totalQuadCount() const;
    const ChunkMeshData& meshFor(const ChunkCoord& coord) const;

    const std::vector<Chunk>& chunks() const { return chunks_; }
    const std::vector<ChunkMeshData>& chunkMeshes() const { return meshes_; }

    uint32_t quadSlotStart(uint32_t chunkIndex) const { return chunkIndex * QUAD_SLOT_CAPACITY; }
    uint32_t getQuadOffset(const ChunkCoord& coord) const;

    std::vector<ChunkGPUInfo> getChunkGPUInfos() const;

private:
    void generateChunkTerrain(Chunk& chunk);
    void meshChunk(size_t index);
    void markDirty(int gridX, int gridZ);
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
    std::vector<bool> dirty_;
    uint32_t totalQuads_ = 0;

    std::vector<ChunkMeshUpdate> pendingUpdates_;
    mutable std::mutex pendingMutex_;

    std::unique_ptr<ThreadPool> pool_;
};

}
