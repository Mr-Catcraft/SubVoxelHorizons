#pragma once

#include "world/chunk.hpp"
#include "world/chunk_slot_allocator.hpp"
#include "world/gen/biome.hpp"
#include "world/gen/climate.hpp"
#include "world/gen/terrain_generator.hpp"
#include "world/light.hpp"
#include "world/thread_pool.hpp"
#include "block/voxel_format.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <deque>
#include <limits>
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

struct ColumnData {
    std::array<uint16_t, CHUNK_SIZE_X * CHUNK_SIZE_Z> height{};
    std::array<uint8_t, CHUNK_SIZE_X * CHUNK_SIZE_Z> biome{};
    std::array<uint8_t, CHUNK_SIZE_X * CHUNK_SIZE_Z> slope{};
    int minH = 0;
    int maxH = 0;
};

class World {
public:
    static constexpr uint32_t QUAD_SLOT_CAPACITY = 4096;
    static constexpr int DEFAULT_VIEW_RADIUS = 8;
    static constexpr int UNLOAD_HYSTERESIS = 2;
    static constexpr int MAX_GEN_PER_FRAME = 32;
    static constexpr int MAX_MESH_PER_FRAME = 48;
    static constexpr int MAX_COLUMN_SCANS_PER_FRAME = 16;

    explicit World(int viewRadius = DEFAULT_VIEW_RADIUS);
    ~World();

    void update(const glm::vec3& cameraPos);

    bool setBlock(int wx, int wy, int wz, BlockType type, uint8_t flags = FLAG_NONE);
    BlockType getBlock(int wx, int wy, int wz) const;
    uint16_t getLight(int wx, int wy, int wz) const;

    bool copyVoxels(const ChunkCoord& coord, uint8_t* out) const {
        std::shared_lock lock(chunksMutex_);
        auto it = chunks_.find(coord);
        if (it == chunks_.end()) return false;
        std::memcpy(out, it->second.chunk.rawData().data(), CHUNK_VOLUME);
        return true;
    }

    const std::vector<ChunkMeshUpdate>& pendingUpdates() const { return pendingUpdates_; }
    void clearPendingUpdates() { pendingUpdates_.clear(); }

    uint32_t slotCapacity() const { return slots_.capacity(); }
    int viewRadius() const { return viewRadius_; }
    size_t totalChunkCount() const;
    size_t totalQuadCount() const { return totalQuads_.load(std::memory_order_relaxed); }

    gen::Climate climateAt(int wx, int wz) const;
    gen::Biome biomeAt(int wx, int wz) const;

    bool columnLoaded(int cx, int cz) const;
    bool columnHasWater(int cx, int cz) const;
    bool columnMeshReady(int cx, int cz) const;

private:
    struct ChunkEntry {
        Chunk chunk;
        SkyCover skyCover{};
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

    struct ColumnTask {
        ChunkCoord coord;
        int32_t distSq;
    };

    struct ColumnTaskCmp {
        bool operator()(const ColumnTask& a, const ColumnTask& b) const {
            return a.distSq > b.distSq;
        }
    };

    struct GenResult {
        ChunkCoord coord;
        Chunk chunk;
        SkyCover skyCover;
    };

    struct MeshResult {
        ChunkCoord coord;
        std::shared_ptr<ChunkMeshData> mesh;
    };

    struct ColumnResult {
        ChunkCoord coord;
        std::shared_ptr<const ColumnData> data;
    };

    void drainCompletedColumns();
    void drainCompletedGens();
    void drainCompletedMeshes();
    void queueChunkStreaming(const glm::ivec3& newCenter);
    void reprioritizeQueues();
    void dispatchMeshJobs();
    void unloadChunk(const ChunkCoord& coord);
    void enqueueGenerate(const ChunkCoord& coord, std::shared_ptr<const ColumnData> data);
    void enqueueMesh(const ChunkCoord& coord);
    void enqueueColumnScan(const ChunkCoord& coord, int32_t distSq);
    void activateColumn(const ChunkCoord& coord, const ColumnData& data);
    bool columnNeeded(const ChunkCoord& coord) const;
    bool neighborhoodReady(const ChunkCoord& coord) const;
    void markDirtyBox(const glm::ivec3& minBlock, const glm::ivec3& maxBlock, bool urgent);
    int32_t horizontalDistSq(const ChunkCoord& coord) const;

    static int floorDiv(int a, int b);
    static int floorMod(int a, int b);

    void generateChunkTerrain(Chunk& chunk, const ColumnData& data) const;
    uint8_t sampleWorldVoxel(int wx, int wy, int wz) const;

    int viewRadius_ = DEFAULT_VIEW_RADIUS;
    size_t maxMeshInFlight_ = 4;

    glm::ivec3 lastStreamCenter_{
        std::numeric_limits<int>::min(),
        std::numeric_limits<int>::min(),
        std::numeric_limits<int>::min()
    };

    ChunkSlotAllocator slots_;

    mutable std::shared_mutex chunksMutex_;
    std::unordered_map<ChunkCoord, ChunkEntry, ChunkCoordHash> chunks_;

    std::unordered_map<ChunkCoord, std::shared_ptr<const ColumnData>, ChunkCoordHash> columnCache_;
    std::unordered_set<ChunkCoord, ChunkCoordHash> columnInFlight_;
    std::unordered_set<ChunkCoord, ChunkCoordHash> activeColumns_;
    std::unordered_map<ChunkCoord, int, ChunkCoordHash> columnExpectedCount_;
    std::unordered_map<ChunkCoord, int, ChunkCoordHash> columnChunkCount_;
    std::unordered_map<ChunkCoord, uint32_t, ChunkCoordHash> columnWaterCount_;
    std::unordered_map<ChunkCoord, int, ChunkCoordHash> columnMeshedCount_;

    std::priority_queue<ColumnTask, std::vector<ColumnTask>, ColumnTaskCmp> pendingColumnQueue_;
    std::unordered_set<ChunkCoord, ChunkCoordHash> pendingColumnSet_;

    std::unordered_set<ChunkCoord, ChunkCoordHash> inFlightGen_;
    std::unordered_set<ChunkCoord, ChunkCoordHash> inFlightMesh_;

    std::priority_queue<GenTask, std::vector<GenTask>, GenTaskCmp> pendingGenQueue_;
    std::unordered_set<ChunkCoord, ChunkCoordHash> pendingGenSet_;

    std::unordered_set<ChunkCoord, ChunkCoordHash> dirtyChunks_;
    std::unordered_set<ChunkCoord, ChunkCoordHash> urgentChunks_;

    std::mutex completionMutex_;
    std::vector<GenResult> completedGens_;
    std::vector<MeshResult> completedMeshes_;
    std::vector<ColumnResult> completedColumns_;

    std::vector<ChunkCoord> scratchUnload_;
    struct DirtyTask {
        ChunkCoord coord;
        int32_t distSq;
        bool urgent;
    };
    std::vector<DirtyTask> scratchDirtyTasks_;

    std::vector<ChunkMeshUpdate> pendingUpdates_;
    std::atomic<uint32_t> totalQuads_{0};

    std::unique_ptr<gen::TerrainGenerator> terrainGen_;
    std::unique_ptr<gen::ClimateSampler> climate_;
    std::unique_ptr<ThreadPool> pool_;
};

}
