#pragma once

#include "world/chunk.hpp"
#include "world/chunk_slot_allocator.hpp"
#include "world/gen/climate.hpp"
#include "world/gen/terrain_generator.hpp"
#include "world/thread_pool.hpp"
#include "world/voxel_format.hpp"

#include <atomic>
#include <cstdint>
#include <deque>
#include <future>
#include <memory>
#include <mutex>
#include <queue>
#include <shared_mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <glm/glm.hpp>

namespace world {

struct ChunkGPUInfo {
    glm::vec4 aabbMin;
    glm::vec4 aabbMax;
    glm::uvec4 offsetCount;
};

struct ChunkMeshUpdate {
    uint32_t slotIndex = 0;
    ChunkCoord coord{};
    std::shared_ptr<const ChunkMeshData> mesh;
};

class World {
public:
    static constexpr uint32_t QUAD_SLOT_CAPACITY = 4096;
    static constexpr int DEFAULT_VIEW_RADIUS = 8;
    static constexpr int UNLOAD_HYSTERESIS = 2;
    static constexpr int MAX_GEN_PER_FRAME  = 32;
    static constexpr int MAX_MESH_PER_FRAME = 32;

    explicit World(int viewRadius = DEFAULT_VIEW_RADIUS);
    ~World();

    void update(const glm::vec3& cameraPos);

    bool setBlock(int wx, int wy, int wz, BlockType type, uint8_t flags = FLAG_NONE);
    BlockType getBlock(int wx, int wy, int wz) const;

    const std::vector<ChunkMeshUpdate>& pendingUpdates() const { return pendingUpdates_; }
    void clearPendingUpdates() { pendingUpdates_.clear(); }

    uint32_t slotCapacity() const { return slots_.capacity(); }

    size_t totalChunkCount() const;
    size_t totalQuadCount() const { return totalQuads_.load(std::memory_order_relaxed); }

    gen::Climate climateAt(int wx, int wz) const;
    gen::Biome biomeAt(int wx, int wz) const;

private:
    struct ChunkEntry {
        Chunk chunk;
        std::shared_ptr<ChunkMeshData> mesh;
        uint32_t slotIndex = ChunkSlotAllocator::INVALID_SLOT;
    };

    struct GenTask {
        ChunkCoord coord;
        int32_t distSq;
    };
    struct GenTaskCmp {
        bool operator()(const GenTask& a, const GenTask& b) const {
            return a.distSq > b.distSq;
        }
    };

    void drainCompletedGens();
    void drainCompletedMeshes();
    void queueChunkStreaming(const glm::ivec3& newCenter);
    void unloadChunk(const ChunkCoord& coord);
    void enqueueGenerate(const ChunkCoord& coord);
    void enqueueMesh(const ChunkCoord& coord);
    void markDirtyAndNeighbors(const ChunkCoord& coord);

    static int floorDiv(int a, int b);
    static int floorMod(int a, int b);
    void generateChunkTerrain(Chunk& chunk) const;

    uint8_t sampleWorldVoxel(int wx, int wy, int wz) const;

    int viewRadius_ = DEFAULT_VIEW_RADIUS;
    glm::ivec3 lastStreamCenter_{
        std::numeric_limits<int>::min(),
        std::numeric_limits<int>::min(),
        std::numeric_limits<int>::min()
    };

    ChunkSlotAllocator slots_;

    mutable std::shared_mutex chunksMutex_;
    std::unordered_map<ChunkCoord, ChunkEntry, ChunkCoordHash> chunks_;

    std::unordered_map<ChunkCoord, std::future<Chunk>, ChunkCoordHash> inFlightGen_;
    std::unordered_map<ChunkCoord, std::future<std::shared_ptr<ChunkMeshData>>, ChunkCoordHash> inFlightMesh_;

    std::priority_queue<GenTask, std::vector<GenTask>, GenTaskCmp> pendingGenQueue_;
    std::unordered_set<ChunkCoord, ChunkCoordHash> pendingGenSet_;
    std::unordered_set<ChunkCoord, ChunkCoordHash> dirtyChunks_;

    std::vector<ChunkMeshUpdate> pendingUpdates_;

    std::atomic<uint32_t> totalQuads_{0};

    std::unique_ptr<ThreadPool> pool_;
    std::unique_ptr<gen::TerrainGenerator> terrainGen_;
    std::unique_ptr<gen::ClimateSampler> climate_;
};

}
