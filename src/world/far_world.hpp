#pragma once

#include "world/far_mesh.hpp"
#include "world/gen/climate.hpp"
#include "world/gen/terrain_generator.hpp"
#include "world/gen/biome.hpp"
#include "block/voxel_format.hpp"

#include <climits>
#include <cstdint>
#include <memory>
#include <unordered_map>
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
    static constexpr int  NEAR_RADIUS       = 6;
    static constexpr int  MAX_RADIUS        = 128;
    static constexpr uint32_t MAX_FAR_SLOTS = 65536;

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

    uint32_t activeColumnCount() const { return static_cast<uint32_t>(active_.size()); }

private:
    struct ColumnKey {
        int cx = 0;
        int cz = 0;
        bool operator==(const ColumnKey& o) const noexcept { return cx == o.cx && cz == o.cz; }
    };
    struct ColumnKeyHash {
        size_t operator()(const ColumnKey& k) const noexcept {
            size_t h = static_cast<size_t>(static_cast<uint32_t>(k.cx)) * 73856093u;
            h ^= static_cast<size_t>(static_cast<uint32_t>(k.cz)) * 19349663u;
            return h;
        }
    };
    struct ActiveColumn {
        uint32_t slot = 0;
        int lod = 0;
        bool waterSuppressed = false;
        bool hasWater = false;
    };

    std::unique_ptr<gen::ClimateSampler> climate_;
    std::unique_ptr<gen::TerrainGenerator> terrainGen_;

    int lastPCX_ = INT_MIN;
    int lastPCZ_ = INT_MIN;
    float lastFov_ = 0.0f;
    uint32_t lastScreenH_ = 0;

    std::unordered_map<ColumnKey, ActiveColumn, ColumnKeyHash> active_;
    std::unordered_set<uint64_t> nearCovered_;
    std::unordered_set<uint64_t> nearWater_;
    std::unordered_set<uint64_t> prevNearCovered_;
    std::unordered_set<uint64_t> prevNearWater_;
    std::vector<uint32_t> freeSlots_;
    std::vector<ColumnKey> missingQueue_;
    std::vector<FarChunkUpdate> pendingUpdates_;

    void initFreeSlots();
    uint32_t allocSlot();
    void freeSlot(uint32_t slot);
    void rebuildMissingQueue(int pcx, int pcz, float fovDegrees, uint32_t screenHeight);
    void generateColumn(int cx, int cz, int lod);
    int computeLod(int cx, int cz, int pcx, int pcz, float fovDegrees, uint32_t screenHeight) const;
    void markColumnDirty(int cx, int cz);
};

}
