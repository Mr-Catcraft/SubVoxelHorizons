#pragma once

#include "world/far_mesh.hpp"
#include "world/gen/climate.hpp"
#include "world/gen/terrain_generator.hpp"
#include "world/gen/biome.hpp"
#include "world/thread_pool.hpp"
#include "block/voxel_format.hpp"

#include <array>
#include <climits>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <unordered_set>
#include <vector>

namespace world {

struct FarChunkUpdate {
    uint32_t slot = 0;
    int cx = 0;
    int cz = 0;
    std::shared_ptr<FarMeshData> mesh;
    bool waterSuppressed = false;
};

class FarWorld {
public:
    static constexpr int NEAR_RADIUS = 6;
    static constexpr int MAX_RADIUS = 127;
    static constexpr int GRID_SIZE = 256;
    static constexpr uint32_t MAX_FAR_SLOTS = GRID_SIZE * GRID_SIZE;
    static constexpr int LOD_COUNT = 5;
    static constexpr int MAX_IN_FLIGHT = 256;
    static constexpr int MAX_APPLY_PER_FRAME = 48;
    static constexpr int MAX_SCAN_PER_FRAME = 8192;
    static constexpr uint32_t MAX_SWEEP_PER_FRAME = 4096;

    explicit FarWorld(uint64_t seed);
    ~FarWorld();

    FarWorld(const FarWorld&) = delete;
    FarWorld& operator=(const FarWorld&) = delete;

    void update(int playerChunkX, int playerChunkZ, float timeBudgetMs, float fovDegrees, uint32_t screenHeight);
    void setNearCovered(int cx, int cz);
    void clearNearCovered();
    void setNearWater(int cx, int cz);
    bool isNearWater(int cx, int cz) const;
    bool isNearCovered(int cx, int cz) const;
    bool farColumnHasWater(int cx, int cz) const;
    void beginNearUpdate();
    void endNearUpdate();

    const std::vector<FarChunkUpdate>& pendingUpdates() const { return pendingUpdates_; }
    void clearPendingUpdates() { pendingUpdates_.clear(); }
    uint32_t activeColumnCount() const { return activeCount_; }

private:
    struct ColumnKey {
        int cx = 0;
        int cz = 0;
    };

    struct Cell {
        int cx = 0;
        int cz = 0;
        int lod = -1;
        bool active = false;
        bool inFlight = false;
        bool waterSuppressed = false;
        bool hasWater = false;
    };

    struct ColumnResult {
        ColumnKey key;
        int lod = 0;
        std::shared_ptr<FarMeshData> mesh;
    };

    static uint32_t cellIndex(int cx, int cz);
    static uint64_t packColumn(int cx, int cz);

    void initScanOffsets();
    void updateLodLimits(float fovDegrees, uint32_t screenHeight);
    int lodForDistance(float distSq) const;
    int desiredLod(int cx, int cz, int currentLod) const;
    bool inRange(int cx, int cz) const;
    void removeColumn(int cx, int cz);
    void sweepDistant();
    void applyCompleted();
    void dispatchJobs();
    void scan(size_t& cursor);
    void consider(int cx, int cz);
    void submitColumn(int cx, int cz, int lod);
    std::shared_ptr<FarMeshData> buildColumn(int cx, int cz, int lod) const;
    void markColumnDirty(int cx, int cz);

    std::unique_ptr<gen::ClimateSampler> climate_;
    std::unique_ptr<gen::TerrainGenerator> terrainGen_;

    int lastPCX_ = INT_MIN;
    int lastPCZ_ = INT_MIN;
    float lastFov_ = 0.0f;
    uint32_t lastScreenH_ = 0;
    size_t nearCursor_ = 0;
    size_t cycleCursor_ = 0;
    uint32_t sweepCursor_ = 0;
    uint32_t activeCount_ = 0;
    int inFlightCount_ = 0;

    std::array<float, LOD_COUNT> lodLimits_{};
    std::vector<Cell> cells_;
    std::unordered_set<uint64_t> dirty_;
    std::unordered_set<uint64_t> nearCovered_;
    std::unordered_set<uint64_t> nearWater_;
    std::unordered_set<uint64_t> prevNearCovered_;
    std::unordered_set<uint64_t> prevNearWater_;
    std::vector<ColumnKey> scanOffsets_;
    std::vector<FarChunkUpdate> pendingUpdates_;

    std::mutex completionMutex_;
    std::vector<ColumnResult> completed_;
    std::deque<ColumnResult> ready_;

    std::unique_ptr<ThreadPool> pool_;
};

}
