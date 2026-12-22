#include "world/world.hpp"
#include "world/mesher.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <thread>

namespace world {

namespace {

uint32_t computeMaxSlots(int viewRadius) {
    const int radius = viewRadius + World::UNLOAD_HYSTERESIS;
    const int d = 2 * radius + 1;
    return static_cast<uint32_t>(d * d * WORLD_CHUNKS_Y);
}

constexpr int SNAP = 18;
constexpr int SNAP_VOL = SNAP * SNAP * SNAP;

}

World::World(int viewRadius): viewRadius_(std::max(1, viewRadius)), slots_(computeMaxSlots(std::max(1, viewRadius))) {
    terrainGen_ = std::make_unique<gen::TerrainGenerator>(12345ULL);
    climate_ = std::make_unique<gen::ClimateSampler>(12345ULL);
    unsigned int hw = std::thread::hardware_concurrency();
    const size_t workers = hw > 1 ? static_cast<size_t>(hw - 1) : 1;
    pool_ = std::make_unique<ThreadPool>(workers);
    chunkBySlot_.assign(slots_.capacity(), nullptr);
}

World::~World() = default;

int World::floorDiv(int a, int b) {
    const int q = a / b;
    const int r = a % b;
    return (r != 0 && ((r < 0) != (b < 0))) ? (q - 1) : q;
}

int World::floorMod(int a, int b) {
    const int m = a % b;
    return m < 0 ? m + b : m;
}

void World::generateChunkTerrain(Chunk& chunk, const ColumnData& data) const {
    const int baseY = chunk.chunkY() * CHUNK_SIZE_Y;
    auto& blocks = chunk.rawDataMutable();

    for (int lz = 0; lz < CHUNK_SIZE_Z; ++lz) {
        for (int lx = 0; lx < CHUNK_SIZE_X; ++lx) {
            const int cidx = lx + CHUNK_SIZE_X * lz;
            const int h = static_cast<int>(data.height[cidx]);

            BlockType topBlock, fillerBlock;
            terrainGen_->getSurfaceBlocks(static_cast<gen::Biome>(data.biome[cidx]), topBlock, fillerBlock);
            if (h <= WORLD_SEA_LEVEL) {
                topBlock = BlockType::Sand;
                fillerBlock = BlockType::Sand;
            }

            for (int ly = 0; ly < CHUNK_SIZE_Y; ++ly) {
                const int wy = baseY + ly;
                uint8_t v = packVoxel(BlockType::Air);
                if (wy > h) {
                    if (wy <= WORLD_SEA_LEVEL) v = packVoxel(BlockType::Water);
                } else if (wy == h) {
                    v = packVoxel(topBlock);
                } else if (wy >= h - 3) {
                    v = packVoxel(fillerBlock);
                } else {
                    v = packVoxel(BlockType::Stone);
                }
                blocks[lx + CHUNK_SIZE_X * (lz + CHUNK_SIZE_Z * ly)] = v;
            }
        }
    }
}

void World::enqueueColumnScan(const ChunkCoord& coord, int32_t distSq) {
    (void)distSq;
    columnInFlight_.insert(coord);
    pool_->submit([this, coord]() {
        auto data = std::make_shared<ColumnData>();
        const int baseX = coord.x * CHUNK_SIZE_X;
        const int baseZ = coord.z * CHUNK_SIZE_Z;
        int minH = WORLD_MAX_Y;
        int maxH = 0;

        for (int lz = 0; lz < CHUNK_SIZE_Z; ++lz) {
            for (int lx = 0; lx < CHUNK_SIZE_X; ++lx) {
                const float wx = static_cast<float>(baseX + lx);
                const float wz = static_cast<float>(baseZ + lz);
                const gen::Climate climate = climate_->sample(wx, wz);
                const int h = terrainGen_->heightAt(wx, wz, climate);
                const int cidx = lx + CHUNK_SIZE_X * lz;
                data->height[cidx] = static_cast<uint16_t>(h);
                data->biome[cidx] = static_cast<uint8_t>(gen::classifyBiome(climate));
                minH = std::min(minH, h);
                maxH = std::max(maxH, h);
            }
        }

        data->minH = minH;
        data->maxH = maxH;

        std::lock_guard<std::mutex> lock(completionMutex_);
        completedColumns_.push_back({coord, std::move(data)});
    });
}

void World::enqueueGenerate(const ChunkCoord& coord, std::shared_ptr<const ColumnData> data) {
    inFlightGen_.insert(coord);
    pool_->submit([this, coord, data = std::move(data)]() {
        Chunk chunk(coord.x, coord.y, coord.z);
        generateChunkTerrain(chunk, *data);
        std::lock_guard<std::mutex> lock(completionMutex_);
        completedGens_.push_back({coord, std::move(chunk)});
    });
}

void World::enqueueMesh(const ChunkCoord& coord) {
    auto snap = std::make_shared<std::array<uint8_t, SNAP_VOL>>();

    {
        std::shared_lock lock(chunksMutex_);

        std::array<Chunk*, 27> neighbors{};
        for (int k = 0; k < 27; ++k) {
            const int dx = (k % 3) - 1;
            const int dy = ((k / 3) % 3) - 1;
            const int dz = (k / 9) - 1;
            const uint32_t slot = slots_.slotFor({coord.x + dx, coord.y + dy, coord.z + dz});
            if (slot != ChunkSlotAllocator::INVALID_SLOT) neighbors[k] = chunkBySlot_[slot];
        }

        Chunk* center = neighbors[13];
        if (!center) return;

        const auto& raw = center->rawData();
        for (int y = 0; y < CHUNK_SIZE_Y; ++y) {
            for (int z = 0; z < CHUNK_SIZE_Z; ++z) {
                const size_t dst = static_cast<size_t>(1 + SNAP * ((1 + z) + SNAP * (1 + y)));
                const size_t src = static_cast<size_t>(CHUNK_SIZE_X * (z + CHUNK_SIZE_Z * y));
                std::memcpy(&(*snap)[dst], &raw[src], CHUNK_SIZE_X);
            }
        }

        for (int sz = 0; sz < SNAP; ++sz) {
            for (int sy = 0; sy < SNAP; ++sy) {
                for (int sx = 0; sx < SNAP; ++sx) {
                    if (sx > 0 && sx < SNAP - 1 && sy > 0 && sy < SNAP - 1 && sz > 0 && sz < SNAP - 1) continue;

                    const int lx = sx - 1;
                    const int ly = sy - 1;
                    const int lz = sz - 1;
                    int cx_off = 0, cy_off = 0, cz_off = 0;
                    int clx = lx, cly = ly, clz = lz;
                    if (lx < 0) { cx_off = -1; clx = CHUNK_SIZE_X - 1; }
                    else if (lx >= CHUNK_SIZE_X) { cx_off = 1; clx = 0; }
                    if (ly < 0) { cy_off = -1; cly = CHUNK_SIZE_Y - 1; }
                    else if (ly >= CHUNK_SIZE_Y) { cy_off = 1; cly = 0; }
                    if (lz < 0) { cz_off = -1; clz = CHUNK_SIZE_Z - 1; }
                    else if (lz >= CHUNK_SIZE_Z) { cz_off = 1; clz = 0; }

                    const int idx = ((cz_off + 1) * 3 + (cy_off + 1)) * 3 + (cx_off + 1);
                    if (Chunk* c = neighbors[idx]) {
                        (*snap)[sx + SNAP * (sz + SNAP * sy)] = c->getRaw(clx, cly, clz);
                    }
                }
            }
        }
    }

    inFlightMesh_.insert(coord);

    const int bx = coord.x * CHUNK_SIZE_X;
    const int by = coord.y * CHUNK_SIZE_Y;
    const int bz = coord.z * CHUNK_SIZE_Z;

    pool_->submit([this, coord, snap, bx, by, bz]() {
        const uint8_t* voxels = snap->data();
        WorldVoxelSampler sampler = [voxels, bx, by, bz](int wx, int wy, int wz) -> uint8_t {
            const int sx = wx - bx + 1;
            const int sy = wy - by + 1;
            const int sz = wz - bz + 1;
            if ((unsigned)sx >= 18u || (unsigned)sy >= 18u || (unsigned)sz >= 18u) {
                return packVoxel(BlockType::Air);
            }
            return voxels[sx + 18 * (sz + 18 * sy)];
        };

        Chunk coordHolder(coord.x, coord.y, coord.z);
        auto result = std::make_shared<ChunkMeshData>(buildGreedyChunkMesh(coordHolder, sampler));

        std::lock_guard<std::mutex> lock(completionMutex_);
        completedMeshes_.push_back({coord, std::move(result)});
    });
}

void World::activateColumn(const ChunkCoord& coord, const ColumnData& data) {
    if (!columnNeeded(coord)) return;
    activeColumns_.insert(coord);

    const int minCy = 0;
    const int maxCy = std::min(WORLD_CHUNKS_Y - 1, (data.maxH + 48) / CHUNK_SIZE_Y);
    const int dx = coord.x - lastStreamCenter_.x;
    const int dz = coord.z - lastStreamCenter_.z;
    const int32_t d2 = dx * dx + dz * dz;

    for (int cy = minCy; cy <= maxCy; ++cy) {
        const ChunkCoord c{coord.x, cy, coord.z};
        if (pendingGenSet_.find(c) != pendingGenSet_.end()) continue;
        if (inFlightGen_.find(c) != inFlightGen_.end()) continue;
        {
            std::shared_lock lock(chunksMutex_);
            if (chunks_.find(c) != chunks_.end()) continue;
        }
        pendingGenQueue_.push({c, d2});
        pendingGenSet_.insert(c);
    }
}

bool World::columnNeeded(const ChunkCoord& coord) const {
    if (lastStreamCenter_.x == std::numeric_limits<int>::min()) return false;
    const int dx = std::abs(coord.x - lastStreamCenter_.x);
    const int dz = std::abs(coord.z - lastStreamCenter_.z);
    return std::max(dx, dz) <= viewRadius_;
}

void World::drainCompletedColumns() {
    std::vector<ColumnResult> results;
    {
        std::lock_guard<std::mutex> lock(completionMutex_);
        results.swap(completedColumns_);
    }
    if (results.empty()) return;

    for (auto& r : results) {
        columnInFlight_.erase(r.coord);
        auto data = std::move(r.data);
        columnCache_[r.coord] = data;
        if (columnNeeded(r.coord)) {
            activateColumn(r.coord, *data);
        }
    }
}

void World::drainCompletedGens() {
    std::vector<GenResult> results;
    {
        std::lock_guard<std::mutex> lock(completionMutex_);
        results.swap(completedGens_);
    }
    if (results.empty()) return;

    std::unique_lock lock(chunksMutex_);
    for (auto& r : results) {
        inFlightGen_.erase(r.coord);
        if (chunks_.find(r.coord) != chunks_.end()) continue;

        const uint32_t slot = slots_.acquire(r.coord);
        if (slot == ChunkSlotAllocator::INVALID_SLOT) continue;

        ChunkEntry entry;
        entry.chunk = std::move(r.chunk);
        entry.slotIndex = slot;
        auto [it, inserted] = chunks_.emplace(r.coord, std::move(entry));
        if (!inserted) {
            slots_.release(r.coord);
            continue;
        }

        chunkBySlot_[slot] = &it->second.chunk;
        columnChunkCount_[{r.coord.x, 0, r.coord.z}] += 1;

        dirtyChunks_.insert(r.coord);

        static const int kDx[6] = {-1, 1, 0, 0, 0, 0};
        static const int kDy[6] = {0, 0, -1, 1, 0, 0};
        static const int kDz[6] = {0, 0, 0, 0, -1, 1};
        for (int d = 0; d < 6; ++d) {
            ChunkCoord ncoord{r.coord.x + kDx[d], r.coord.y + kDy[d], r.coord.z + kDz[d]};
            if (chunks_.find(ncoord) != chunks_.end()) {
                dirtyChunks_.insert(ncoord);
            }
        }
    }
}

void World::drainCompletedMeshes() {
    std::vector<MeshResult> results;
    {
        std::lock_guard<std::mutex> lock(completionMutex_);
        results.swap(completedMeshes_);
    }
    if (results.empty()) return;

    std::unique_lock lock(chunksMutex_);
    for (auto& r : results) {
        inFlightMesh_.erase(r.coord);
        auto it = chunks_.find(r.coord);
        if (it == chunks_.end()) continue;

        const uint32_t oldQuads = it->second.mesh ? static_cast<uint32_t>(it->second.mesh->quads.size()) : 0u;
        const uint32_t newQuads = static_cast<uint32_t>(r.mesh->quads.size());
        const uint32_t oldWater = it->second.mesh ? it->second.mesh->waterCount : 0u;
        const uint32_t newWater = r.mesh->waterCount;
        const bool hadMesh = it->second.mesh != nullptr;

        it->second.mesh = std::move(r.mesh);

        const ChunkCoord col{r.coord.x, 0, r.coord.z};
        if (!hadMesh && it->second.mesh) {
            columnMeshedCount_[col] += 1;
        }
        auto& wc = columnWaterCount_[col];
        wc = wc - oldWater + newWater;
        if (wc == 0) columnWaterCount_.erase(col);

        ChunkMeshUpdate update;
        update.slotIndex = it->second.slotIndex;
        update.coord = r.coord;
        update.mesh = it->second.mesh;
        pendingUpdates_.push_back(std::move(update));

        if (newQuads > oldQuads) totalQuads_.fetch_add(newQuads - oldQuads, std::memory_order_relaxed);
        else                     totalQuads_.fetch_sub(oldQuads - newQuads, std::memory_order_relaxed);
    }
}

uint8_t World::sampleWorldVoxel(int wx, int wy, int wz) const {
    if (wy < 0 || wy >= WORLD_MAX_Y) return packVoxel(BlockType::Air);

    const int cx = floorDiv(wx, CHUNK_SIZE_X);
    const int cy = floorDiv(wy, CHUNK_SIZE_Y);
    const int cz = floorDiv(wz, CHUNK_SIZE_Z);

    auto it = chunks_.find(ChunkCoord{cx, cy, cz});
    if (it == chunks_.end()) return packVoxel(BlockType::Air);

    const int lx = floorMod(wx, CHUNK_SIZE_X);
    const int ly = floorMod(wy, CHUNK_SIZE_Y);
    const int lz = floorMod(wz, CHUNK_SIZE_Z);
    return it->second.chunk.getRaw(lx, ly, lz);
}

BlockType World::getBlock(int wx, int wy, int wz) const {
    std::shared_lock lock(chunksMutex_);
    return unpackBlockType(sampleWorldVoxel(wx, wy, wz));
}

bool World::setBlock(int wx, int wy, int wz, BlockType type, uint8_t flags) {
    if (wy < 0 || wy >= WORLD_MAX_Y) return false;

    const int cx = floorDiv(wx, CHUNK_SIZE_X);
    const int cy = floorDiv(wy, CHUNK_SIZE_Y);
    const int cz = floorDiv(wz, CHUNK_SIZE_Z);

    const int lx = floorMod(wx, CHUNK_SIZE_X);
    const int ly = floorMod(wy, CHUNK_SIZE_Y);
    const int lz = floorMod(wz, CHUNK_SIZE_Z);

    const uint8_t newVoxel = packVoxel(type, flags);
    {
        std::unique_lock lock(chunksMutex_);
        auto it = chunks_.find({cx, cy, cz});
        if (it == chunks_.end()) return false;
        if (it->second.chunk.getRaw(lx, ly, lz) == newVoxel) return false;
        it->second.chunk.setRaw(lx, ly, lz, newVoxel);
    }

    markDirtyAndNeighbors({cx, cy, cz});
    if (lx == 0)                  markDirtyAndNeighbors({cx - 1, cy, cz});
    if (lx == CHUNK_SIZE_X - 1)   markDirtyAndNeighbors({cx + 1, cy, cz});
    if (ly == 0)                  markDirtyAndNeighbors({cx, cy - 1, cz});
    if (ly == CHUNK_SIZE_Y - 1)   markDirtyAndNeighbors({cx, cy + 1, cz});
    if (lz == 0)                  markDirtyAndNeighbors({cx, cy, cz - 1});
    if (lz == CHUNK_SIZE_Z - 1)   markDirtyAndNeighbors({cx, cy, cz + 1});

    return true;
}

void World::markDirtyAndNeighbors(const ChunkCoord& coord) {
    dirtyChunks_.insert(coord);
}

void World::unloadChunk(const ChunkCoord& coord) {
    uint32_t slot = ChunkSlotAllocator::INVALID_SLOT;
    const ChunkCoord col{coord.x, 0, coord.z};
    bool columnEmpty = false;
    {
        std::unique_lock lock(chunksMutex_);
        auto it = chunks_.find(coord);
        if (it == chunks_.end()) return;
        slot = it->second.slotIndex;
        totalQuads_.fetch_sub(it->second.mesh ? static_cast<uint32_t>(it->second.mesh->quads.size()) : 0u, std::memory_order_relaxed);
        if (it->second.mesh && it->second.mesh->waterCount > 0) {
            auto wit = columnWaterCount_.find(col);
            if (wit != columnWaterCount_.end()) {
                const uint32_t wc = it->second.mesh->waterCount;
                if (wit->second > wc) wit->second -= wc;
                else columnWaterCount_.erase(wit);
            }
        }
        if (it->second.mesh) {
            auto mit = columnMeshedCount_.find(col);
            if (mit != columnMeshedCount_.end() && --mit->second <= 0) {
                columnMeshedCount_.erase(mit);
            }
        }
        chunkBySlot_[slot] = nullptr;
        chunks_.erase(it);

        auto cit = columnChunkCount_.find(col);
        if (cit != columnChunkCount_.end()) {
            cit->second -= 1;
            if (cit->second <= 0) {
                columnChunkCount_.erase(cit);
                columnEmpty = true;
            }
        } else {
            columnEmpty = true;
        }
    }
    slots_.release(coord);

    ChunkMeshUpdate clearUpdate;
    clearUpdate.slotIndex = slot;
    clearUpdate.coord = coord;
    clearUpdate.mesh = std::make_shared<ChunkMeshData>();
    pendingUpdates_.push_back(std::move(clearUpdate));

    if (columnEmpty) {
        activeColumns_.erase(col);
        if (!columnNeeded(col)) columnCache_.erase(col);
    }
}

void World::queueChunkStreaming(const glm::ivec3& newCenter) {
    scratchUnload_.clear();
    {
        std::shared_lock lock(chunksMutex_);
        scratchUnload_.reserve(chunks_.size());
        for (const auto& [coord, entry] : chunks_) {
            const int hDist = std::max(std::abs(coord.x - newCenter.x), std::abs(coord.z - newCenter.z));
            if (hDist > viewRadius_ + UNLOAD_HYSTERESIS) scratchUnload_.push_back(coord);
        }
    }
    for (const auto& c : scratchUnload_) unloadChunk(c);

    for (int dz = -viewRadius_; dz <= viewRadius_; ++dz) {
        for (int dx = -viewRadius_; dx <= viewRadius_; ++dx) {
            const ChunkCoord col{newCenter.x + dx, 0, newCenter.z + dz};
            if (activeColumns_.find(col) != activeColumns_.end()) continue;

            auto cacheIt = columnCache_.find(col);
            if (cacheIt != columnCache_.end()) {
                activateColumn(col, *cacheIt->second);
                continue;
            }

            if (columnInFlight_.find(col) != columnInFlight_.end()) continue;
            if (pendingColumnSet_.find(col) != pendingColumnSet_.end()) continue;

            pendingColumnQueue_.push({col, dx * dx + dz * dz});
            pendingColumnSet_.insert(col);
        }
    }
}

void World::update(const glm::vec3& cameraPos) {
    drainCompletedColumns();
    drainCompletedGens();
    drainCompletedMeshes();

    const glm::ivec3 newCenter{
        floorDiv(static_cast<int>(std::floor(cameraPos.x)), CHUNK_SIZE_X),
        floorDiv(static_cast<int>(std::floor(cameraPos.y)), CHUNK_SIZE_Y),
        floorDiv(static_cast<int>(std::floor(cameraPos.z)), CHUNK_SIZE_Z)
    };

    const bool moved =
        (newCenter.x != lastStreamCenter_.x) ||
        (newCenter.z != lastStreamCenter_.z);

    if (moved) {
        lastStreamCenter_ = newCenter;
        queueChunkStreaming(newCenter);
    }

    int scanCount = 0;
    int scanProcessed = 0;
    while (!pendingColumnQueue_.empty() && scanCount < MAX_COLUMN_SCANS_PER_FRAME && scanProcessed < MAX_COLUMN_SCANS_PER_FRAME * 4) {
        const ColumnTask task = pendingColumnQueue_.top();
        pendingColumnQueue_.pop();
        ++scanProcessed;
        pendingColumnSet_.erase(task.coord);
        if (!columnNeeded(task.coord)) continue;
        if (columnCache_.find(task.coord) != columnCache_.end()) {
            activateColumn(task.coord, *columnCache_[task.coord]);
            continue;
        }
        if (columnInFlight_.find(task.coord) != columnInFlight_.end()) continue;
        enqueueColumnScan(task.coord, task.distSq);
        ++scanCount;
    }

    int genCount = 0;
    int genProcessed = 0;
    while (!pendingGenQueue_.empty() && genCount < MAX_GEN_PER_FRAME && genProcessed < MAX_GEN_PER_FRAME * 4) {
        const GenTask task = pendingGenQueue_.top();
        pendingGenQueue_.pop();
        ++genProcessed;
        pendingGenSet_.erase(task.coord);

        if (!columnNeeded({task.coord.x, 0, task.coord.z})) continue;

        {
            std::shared_lock lock(chunksMutex_);
            if (chunks_.find(task.coord) != chunks_.end()) continue;
        }
        if (inFlightGen_.find(task.coord) != inFlightGen_.end()) continue;

        auto cacheIt = columnCache_.find({task.coord.x, 0, task.coord.z});
        if (cacheIt == columnCache_.end()) continue;

        enqueueGenerate(task.coord, cacheIt->second);
        ++genCount;
    }

    if (!dirtyChunks_.empty()) {
        const auto start = std::chrono::steady_clock::now();
        int meshCount = 0;
        scratchRemain_.clear();
        scratchRemain_.reserve(dirtyChunks_.size());
        scratchDirty_.assign(dirtyChunks_.begin(), dirtyChunks_.end());
        std::sort(scratchDirty_.begin(), scratchDirty_.end(), [this](const ChunkCoord& a, const ChunkCoord& b) {
            const int adx = a.x - lastStreamCenter_.x;
            const int adz = a.z - lastStreamCenter_.z;
            const int bdx = b.x - lastStreamCenter_.x;
            const int bdz = b.z - lastStreamCenter_.z;
            return adx * adx + adz * adz < bdx * bdx + bdz * bdz;
        });

        for (const auto& coord : scratchDirty_) {
            const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - start).count();
            if (meshCount >= MAX_MESH_PER_FRAME || elapsed > 900) {
                scratchRemain_.push_back(coord);
                continue;
            }
            if (inFlightMesh_.find(coord) != inFlightMesh_.end()) {
                scratchRemain_.push_back(coord);
                continue;
            }
            {
                std::shared_lock lock(chunksMutex_);
                if (chunks_.find(coord) == chunks_.end()) continue;
            }
            enqueueMesh(coord);
            ++meshCount;
        }

        dirtyChunks_.clear();
        for (const auto& c : scratchRemain_) dirtyChunks_.insert(c);
    }
}

size_t World::totalChunkCount() const {
    std::shared_lock lock(chunksMutex_);
    return chunks_.size();
}

gen::Climate World::climateAt(int wx, int wz) const {
    return climate_->sample(static_cast<float>(wx), static_cast<float>(wz));
}

gen::Biome World::biomeAt(int wx, int wz) const {
    return gen::classifyBiome(climateAt(wx, wz));
}

bool World::columnLoaded(int cx, int cz) const {
    std::shared_lock lock(chunksMutex_);
    auto it = columnChunkCount_.find(ChunkCoord{cx, 0, cz});
    return it != columnChunkCount_.end() && it->second > 0;
}

bool World::columnHasWater(int cx, int cz) const {
    std::shared_lock lock(chunksMutex_);
    auto it = columnWaterCount_.find(ChunkCoord{cx, 0, cz});
    return it != columnWaterCount_.end() && it->second > 0;
}

bool World::columnMeshReady(int cx, int cz) const {
    std::shared_lock lock(chunksMutex_);
    auto it = columnMeshedCount_.find(ChunkCoord{cx, 0, cz});
    return it != columnMeshedCount_.end() && it->second > 0;
}

}
