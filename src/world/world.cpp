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

bool isAllAir(const std::array<uint8_t, CHUNK_VOLUME>& voxels) {
    return std::all_of(voxels.begin(), voxels.end(), [](uint8_t v) {
        return unpackBlockType(v) == BlockType::Air;
    });
}

uint32_t meshQuadCount(const std::shared_ptr<ChunkMeshData>& mesh) {
    return mesh ? mesh->waterOffset + mesh->waterCount : 0u;
}

}

World::World(int viewRadius): viewRadius_(std::max(1, viewRadius)), slots_(computeMaxSlots(std::max(1, viewRadius))) {
    terrainGen_ = std::make_unique<gen::TerrainGenerator>(12345ULL);
    climate_ = std::make_unique<gen::ClimateSampler>(12345ULL);
    unsigned int hw = std::thread::hardware_concurrency();
    const size_t workers = hw > 1 ? static_cast<size_t>(hw - 1) : 1;
    maxMeshInFlight_ = workers * 4;
    pool_ = std::make_unique<ThreadPool>(workers);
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

int32_t World::horizontalDistSq(const ChunkCoord& coord) const {
    const int dx = coord.x - lastStreamCenter_.x;
    const int dz = coord.z - lastStreamCenter_.z;
    return dx * dx + dz * dz;
}

void World::generateChunkTerrain(Chunk& chunk, const ColumnData& data) const {
    const int baseY = chunk.chunkY() * CHUNK_SIZE_Y;
    auto& blocks = chunk.rawDataMutable();
    for (int lz = 0; lz < CHUNK_SIZE_Z; ++lz) {
        for (int lx = 0; lx < CHUNK_SIZE_X; ++lx) {
            const int cidx = lx + CHUNK_SIZE_X * lz;
            const int h = static_cast<int>(data.height[cidx]);
            BlockType topBlock, fillerBlock;
            terrainGen_->getSurfaceBlocks(static_cast<gen::Biome>(data.biome[cidx]), topBlock, fillerBlock, h);
            const int slope = static_cast<int>(data.slope[cidx]);
            if (slope >= 3) {
                topBlock = BlockType::Stone;
                fillerBlock = BlockType::Stone;
            } else if (slope >= 2 && topBlock == BlockType::Snow) {
                topBlock = BlockType::Stone;
            }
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
                    const int wx = chunk.chunkX() * CHUNK_SIZE_X + lx;
                    const int wz = chunk.chunkZ() * CHUNK_SIZE_Z + lz;
                    if (terrainGen_->isCave(wx, wy, wz, h)) {
                        v = packVoxel(BlockType::Air);
                    } else {
                        v = packVoxel(BlockType::Stone);
                    }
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
        constexpr int kPad = 1;
        constexpr int kPadW = CHUNK_SIZE_X + 2 * kPad;
        constexpr int kPadH = CHUNK_SIZE_Z + 2 * kPad;
        std::array<int, kPadW * kPadH> hpad{};
        for (int pz = 0; pz < kPadH; ++pz) {
            for (int px = 0; px < kPadW; ++px) {
                const int wx = baseX + px - kPad;
                const int wz = baseZ + pz - kPad;
                const float fx = static_cast<float>(wx);
                const float fz = static_cast<float>(wz);
                const gen::Climate climate = climate_->sample(fx, fz);
                const int h = terrainGen_->heightAt(fx, fz, climate);
                hpad[px + kPadW * pz] = h;
                if (px >= kPad && px < kPad + CHUNK_SIZE_X &&
                    pz >= kPad && pz < kPad + CHUNK_SIZE_Z) {
                    const int lx = px - kPad;
                    const int lz = pz - kPad;
                    const int cidx = lx + CHUNK_SIZE_X * lz;
                    data->height[cidx] = static_cast<uint16_t>(h);
                    data->biome[cidx] = static_cast<uint8_t>(gen::classifyBiome(climate));
                    minH = std::min(minH, h);
                    maxH = std::max(maxH, h);
                }
            }
        }
        for (int lz = 0; lz < CHUNK_SIZE_Z; ++lz) {
            for (int lx = 0; lx < CHUNK_SIZE_X; ++lx) {
                const int px = lx + kPad;
                const int pz = lz + kPad;
                const int dx = std::abs(hpad[(px + 1) + kPadW * pz] - hpad[(px - 1) + kPadW * pz]);
                const int dz = std::abs(hpad[px + kPadW * (pz + 1)] - hpad[px + kPadW * (pz - 1)]);
                const int slope = (dx + dz) / 2;
                data->slope[lx + CHUNK_SIZE_X * lz] = static_cast<uint8_t>(std::min(slope, 255));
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
        const SkyCover cover = computeSkyCover(chunk.rawData());
        std::lock_guard<std::mutex> lock(completionMutex_);
        completedGens_.push_back({coord, std::move(chunk), cover});
    });
}

void World::enqueueMesh(const ChunkCoord& coord) {
    auto snapshot = std::make_shared<LightSnapshot>();
    snapshot->chunkY = coord.y;
    {
        std::shared_lock lock(chunksMutex_);
        if (chunks_.find(coord) == chunks_.end()) return;
        for (int k = 0; k < LIGHT_NEIGHBORS; ++k) {
            const int dx = (k % 3) - 1;
            const int dz = ((k / 3) % 3) - 1;
            const int dy = (k / 9) - 1;
            auto it = chunks_.find({coord.x + dx, coord.y + dy, coord.z + dz});
            if (it == chunks_.end()) continue;
            snapshot->voxels[k] = it->second.chunk.rawData();
            snapshot->present[k] = true;
        }
        for (int nz = 0; nz < 3; ++nz) {
            for (int nx = 0; nx < 3; ++nx) {
                const ChunkCoord col{coord.x + nx - 1, 0, coord.z + nz - 1};
                if (columnChunkCount_.find(col) == columnChunkCount_.end()) continue;
                snapshot->columnPresent[nx + 3 * nz] = true;
                std::array<int, CHUNK_SIZE_X * CHUNK_SIZE_Z> sky;
                sky.fill(MAX_LIGHT);
                auto expected = columnExpectedCount_.find(col);
                const int top = expected != columnExpectedCount_.end() ? expected->second : 0;
                for (int cy = coord.y + 2; cy < top; ++cy) {
                    auto it = chunks_.find({col.x, cy, col.z});
                    if (it == chunks_.end()) continue;
                    for (size_t i = 0; i < sky.size(); ++i) sky[i] -= it->second.skyCover[i];
                }
                for (int z = 0; z < CHUNK_SIZE_Z; ++z) {
                    for (int x = 0; x < CHUNK_SIZE_X; ++x) {
                        const int dst = (nx * CHUNK_SIZE_X + x) + LIGHT_DIM * (nz * CHUNK_SIZE_Z + z);
                        snapshot->skyEntry[dst] = static_cast<uint8_t>(std::max(0, sky[x + CHUNK_SIZE_X * z]));
                    }
                }
            }
        }
    }
    inFlightMesh_.insert(coord);
    pool_->submit([this, coord, snapshot]() {
        thread_local LightSolver solver;
        const LightResult light = solver.solve(*snapshot);
        auto result = std::make_shared<ChunkMeshData>();
        if (!isAllAir(snapshot->voxels[LIGHT_CENTER])) {
            const int bx = coord.x * CHUNK_SIZE_X;
            const int by = coord.y * CHUNK_SIZE_Y;
            const int bz = coord.z * CHUNK_SIZE_Z;
            const LightSnapshot* source = snapshot.get();
            WorldVoxelSampler sampler = [source, bx, by, bz](int wx, int wy, int wz) -> uint8_t {
                const int x = wx - bx + CHUNK_SIZE_X;
                const int y = wy - by + CHUNK_SIZE_Y;
                const int z = wz - bz + CHUNK_SIZE_Z;
                if (static_cast<unsigned>(x) >= static_cast<unsigned>(LIGHT_DIM) ||
                    static_cast<unsigned>(y) >= static_cast<unsigned>(LIGHT_DIM) ||
                    static_cast<unsigned>(z) >= static_cast<unsigned>(LIGHT_DIM)) {
                    return packVoxel(BlockType::Air);
                }
                const int k = x / CHUNK_SIZE_X + 3 * (z / CHUNK_SIZE_Z + 3 * (y / CHUNK_SIZE_Y));
                const int i = x % CHUNK_SIZE_X + CHUNK_SIZE_X * (z % CHUNK_SIZE_Z + CHUNK_SIZE_Z * (y % CHUNK_SIZE_Y));
                return source->voxels[k][i];
            };
            WorldLightSampler lightSampler = [source, bx, by, bz](int wx, int wy, int wz) -> uint16_t {
                const int x = wx - bx;
                const int y = wy - by;
                const int z = wz - bz;
                const int nx = (x + CHUNK_SIZE_X) / CHUNK_SIZE_X;
                const int nz = (z + CHUNK_SIZE_Z) / CHUNK_SIZE_Z;
                if (!source->columnPresent[nx + 3 * nz]) return LIGHT_FULL_SKY;
                return solver.sample(x, y, z);
            };
            Chunk coordHolder(coord.x, coord.y, coord.z);
            *result = buildGreedyChunkMesh(coordHolder, sampler, lightSampler);
        }
        result->light = light.data;
        result->uniformLight = light.uniform;
        std::lock_guard<std::mutex> lock(completionMutex_);
        completedMeshes_.push_back({coord, std::move(result)});
    });
}

void World::activateColumn(const ChunkCoord& coord, const ColumnData& data) {
    if (!columnNeeded(coord)) return;
    activeColumns_.insert(coord);
    const int minCy = 0;
    const int maxCy = std::min(WORLD_CHUNKS_Y - 1, (data.maxH + 48) / CHUNK_SIZE_Y);
    {
        std::unique_lock lock(chunksMutex_);
        columnExpectedCount_[coord] = maxCy - minCy + 1;
    }
    const int32_t d2 = horizontalDistSq(coord);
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

bool World::neighborhoodReady(const ChunkCoord& coord) const {
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            const ChunkCoord col{coord.x + dx, 0, coord.z + dz};
            if (!columnNeeded(col)) continue;
            auto expected = columnExpectedCount_.find(col);
            if (expected == columnExpectedCount_.end()) return false;
            auto count = columnChunkCount_.find(col);
            if (count == columnChunkCount_.end() || count->second < expected->second) return false;
        }
    }
    return true;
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
        const int hDist = std::max(std::abs(r.coord.x - lastStreamCenter_.x), std::abs(r.coord.z - lastStreamCenter_.z));
        if (hDist > viewRadius_ + UNLOAD_HYSTERESIS) continue;
        if (chunks_.find(r.coord) != chunks_.end()) continue;
        const uint32_t slot = slots_.acquire(r.coord);
        if (slot == ChunkSlotAllocator::INVALID_SLOT) continue;
        ChunkEntry entry;
        entry.chunk = std::move(r.chunk);
        entry.skyCover = r.skyCover;
        entry.slotIndex = slot;
        auto [it, inserted] = chunks_.emplace(r.coord, std::move(entry));
        if (!inserted) {
            slots_.release(r.coord);
            continue;
        }
        columnChunkCount_[{r.coord.x, 0, r.coord.z}] += 1;
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dz = -1; dz <= 1; ++dz) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const ChunkCoord n{r.coord.x + dx, r.coord.y + dy, r.coord.z + dz};
                    if (chunks_.find(n) != chunks_.end()) dirtyChunks_.insert(n);
                }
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
        const uint32_t oldQuads = meshQuadCount(it->second.mesh);
        const uint32_t newQuads = meshQuadCount(r.mesh);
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

uint16_t World::getLight(int wx, int wy, int wz) const {
    std::shared_lock lock(chunksMutex_);
    auto it = chunks_.find({floorDiv(wx, CHUNK_SIZE_X), floorDiv(wy, CHUNK_SIZE_Y), floorDiv(wz, CHUNK_SIZE_Z)});
    if (it == chunks_.end() || !it->second.mesh) return LIGHT_FULL_SKY;
    const auto& mesh = *it->second.mesh;
    if (!mesh.light) return mesh.uniformLight;
    const int lx = floorMod(wx, CHUNK_SIZE_X);
    const int ly = floorMod(wy, CHUNK_SIZE_Y);
    const int lz = floorMod(wz, CHUNK_SIZE_Z);
    return (*mesh.light)[lx + CHUNK_SIZE_X * (lz + CHUNK_SIZE_Z * ly)];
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
    bool lightChanged = false;
    int lowestY = wy;
    {
        std::unique_lock lock(chunksMutex_);
        auto it = chunks_.find({cx, cy, cz});
        if (it == chunks_.end()) return false;
        const uint8_t oldVoxel = it->second.chunk.getRaw(lx, ly, lz);
        if (oldVoxel == newVoxel) return false;
        it->second.chunk.setRaw(lx, ly, lz, newVoxel);
        it->second.skyCover = computeSkyCover(it->second.chunk.rawData());
        const auto& table = lightTable();
        lightChanged = !(table[oldVoxel] == table[newVoxel]);
        if (lightChanged && table[oldVoxel].skyFall != table[newVoxel].skyFall) {
            auto expected = columnExpectedCount_.find({cx, 0, cz});
            const int topY = expected != columnExpectedCount_.end() ? expected->second * CHUNK_SIZE_Y : WORLD_MAX_Y;
            bool covered = false;
            for (int y = wy + 1; y < topY && !covered; ++y) {
                covered = table[sampleWorldVoxel(wx, y, wz)].skyFall >= MAX_LIGHT;
            }
            if (!covered) {
                while (lowestY > 0 && table[sampleWorldVoxel(wx, lowestY - 1, wz)].skyFall < MAX_LIGHT) --lowestY;
            }
        }
    }
    markDirtyBox({wx - 1, wy - 1, wz - 1}, {wx + 1, wy + 1, wz + 1}, true);
    if (lightChanged) {
        markDirtyBox(
            {wx - MAX_LIGHT, lowestY - MAX_LIGHT, wz - MAX_LIGHT},
            {wx + MAX_LIGHT, wy + MAX_LIGHT, wz + MAX_LIGHT},
            false);
    }
    return true;
}

void World::markDirtyBox(const glm::ivec3& minBlock, const glm::ivec3& maxBlock, bool urgent) {
    std::shared_lock lock(chunksMutex_);
    for (int cy = floorDiv(minBlock.y, CHUNK_SIZE_Y); cy <= floorDiv(maxBlock.y, CHUNK_SIZE_Y); ++cy) {
        for (int cz = floorDiv(minBlock.z, CHUNK_SIZE_Z); cz <= floorDiv(maxBlock.z, CHUNK_SIZE_Z); ++cz) {
            for (int cx = floorDiv(minBlock.x, CHUNK_SIZE_X); cx <= floorDiv(maxBlock.x, CHUNK_SIZE_X); ++cx) {
                const ChunkCoord c{cx, cy, cz};
                if (chunks_.find(c) == chunks_.end()) continue;
                dirtyChunks_.insert(c);
                if (urgent) urgentChunks_.insert(c);
            }
        }
    }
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
        totalQuads_.fetch_sub(meshQuadCount(it->second.mesh), std::memory_order_relaxed);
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
        if (columnEmpty) columnExpectedCount_.erase(col);
    }
    dirtyChunks_.erase(coord);
    urgentChunks_.erase(coord);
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
    for (auto it = activeColumns_.begin(); it != activeColumns_.end();) {
        if (columnNeeded(*it)) {
            ++it;
            continue;
        }
        {
            std::unique_lock lock(chunksMutex_);
            if (columnChunkCount_.find(*it) == columnChunkCount_.end()) {
                columnExpectedCount_.erase(*it);
                columnCache_.erase(*it);
            }
        }
        it = activeColumns_.erase(it);
    }
    reprioritizeQueues();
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

void World::reprioritizeQueues() {
    std::vector<ColumnTask> columns;
    columns.reserve(pendingColumnQueue_.size());
    while (!pendingColumnQueue_.empty()) {
        columns.push_back(pendingColumnQueue_.top());
        pendingColumnQueue_.pop();
    }
    for (auto& task : columns) {
        task.distSq = horizontalDistSq(task.coord);
        pendingColumnQueue_.push(task);
    }
    std::vector<GenTask> gens;
    gens.reserve(pendingGenQueue_.size());
    while (!pendingGenQueue_.empty()) {
        gens.push_back(pendingGenQueue_.top());
        pendingGenQueue_.pop();
    }
    for (auto& task : gens) {
        task.distSq = horizontalDistSq(task.coord);
        pendingGenQueue_.push(task);
    }
}

void World::dispatchMeshJobs() {
    if (dirtyChunks_.empty() || inFlightMesh_.size() >= maxMeshInFlight_) return;
    const auto start = std::chrono::steady_clock::now();
    int meshCount = 0;
    scratchDirty_.assign(dirtyChunks_.begin(), dirtyChunks_.end());
    std::sort(scratchDirty_.begin(), scratchDirty_.end(), [this](const ChunkCoord& a, const ChunkCoord& b) {
        const bool au = urgentChunks_.find(a) != urgentChunks_.end();
        const bool bu = urgentChunks_.find(b) != urgentChunks_.end();
        if (au != bu) return au;
        return horizontalDistSq(a) < horizontalDistSq(b);
    });
    for (const auto& coord : scratchDirty_) {
        if (meshCount >= MAX_MESH_PER_FRAME || inFlightMesh_.size() >= maxMeshInFlight_) break;
        const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - start).count();
        if (meshCount > 0 && elapsed > 900) break;
        if (inFlightMesh_.find(coord) != inFlightMesh_.end()) continue;
        const bool urgent = urgentChunks_.find(coord) != urgentChunks_.end();
        if (!urgent && !neighborhoodReady(coord)) continue;
        enqueueMesh(coord);
        dirtyChunks_.erase(coord);
        urgentChunks_.erase(coord);
        ++meshCount;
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
    dispatchMeshJobs();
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
    const ChunkCoord col{cx, 0, cz};
    auto expected = columnExpectedCount_.find(col);
    auto meshed = columnMeshedCount_.find(col);
    return expected != columnExpectedCount_.end() &&
           meshed != columnMeshedCount_.end() &&
           meshed->second >= expected->second;
}

}
