#include "world/world.hpp"
#include "world/mesher.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <memory>
#include <thread>

namespace world {

namespace {

uint32_t computeMaxSlots(int viewRadius) {
    const int d = 2 * viewRadius + 1;
    return static_cast<uint32_t>(d * d * 16);
}

}

World::World(int viewRadius)
    : viewRadius_(std::max(1, viewRadius)),
      slots_(computeMaxSlots(std::max(1, viewRadius))) {
    terrainGen_ = std::make_unique<gen::TerrainGenerator>(12345ULL);
    climate_ = std::make_unique<gen::ClimateSampler>(12345ULL);
    unsigned int hw = std::thread::hardware_concurrency();
    pool_ = std::make_unique<ThreadPool>(std::max<size_t>(1, hw == 0 ? 1 : hw));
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

void World::generateChunkTerrain(Chunk& chunk) const {
    const int baseX = chunk.chunkX() * CHUNK_SIZE_X;
    const int baseY = chunk.chunkY() * CHUNK_SIZE_Y;
    const int baseZ = chunk.chunkZ() * CHUNK_SIZE_Z;

    for (int lz = 0; lz < CHUNK_SIZE_Z; ++lz) {
        for (int lx = 0; lx < CHUNK_SIZE_X; ++lx) {
            const int wx = baseX + lx;
            const int wz = baseZ + lz;

            const float fx = static_cast<float>(wx);
            const float fz = static_cast<float>(wz);
            const gen::Climate climate = climate_->sample(fx, fz);
            const gen::Biome biome = gen::classifyBiome(climate);

            const int h = terrainGen_->heightAt(fx, fz, climate);

            BlockType topBlock, fillerBlock;
            terrainGen_->getSurfaceBlocks(climate, biome, topBlock, fillerBlock);

            if (h <= WORLD_SEA_LEVEL) {
                topBlock = BlockType::Sand;
                fillerBlock = BlockType::Sand;
            }

            for (int ly = 0; ly < CHUNK_SIZE_Y; ++ly) {
                const int wy = baseY + ly;

                if (wy > h) {
                    if (wy <= WORLD_SEA_LEVEL) {
                        chunk.setBlock(lx, ly, lz, BlockType::Water);
                    }
                    continue;
                }

                BlockType bt;
                if (wy == h) {
                    bt = topBlock;
                } else if (wy >= h - 3) {
                    bt = fillerBlock;
                } else {
                    bt = BlockType::Stone;
                }
                chunk.setBlock(lx, ly, lz, bt);
            }
        }
    }
}

void World::enqueueGenerate(const ChunkCoord& coord) {
    inFlightGen_.emplace(coord, pool_->enqueue([this, coord]() {
        Chunk chunk(coord.x, coord.y, coord.z);
        generateChunkTerrain(chunk);
        return chunk;
    }));
}

void World::enqueueMesh(const ChunkCoord& coord) {
    constexpr int SNAP = 18;
    constexpr int SNAP_VOL = SNAP * SNAP * SNAP;

    const int bx = coord.x * CHUNK_SIZE_X;
    const int by = coord.y * CHUNK_SIZE_Y;
    const int bz = coord.z * CHUNK_SIZE_Z;

    auto snap = std::make_shared<std::array<uint8_t, SNAP_VOL>>();

    {
        std::shared_lock lock(chunksMutex_);

        std::array<const Chunk*, 27> neighbors{};
        for (int k = 0; k < 27; ++k) {
            const int dx = (k % 3) - 1;
            const int dy = ((k / 3) % 3) - 1;
            const int dz = (k / 9) - 1;
            auto it = chunks_.find({coord.x + dx, coord.y + dy, coord.z + dz});
            if (it != chunks_.end()) neighbors[k] = &it->second.chunk;
        }

        for (int sz = 0; sz < SNAP; ++sz) {
            for (int sy = 0; sy < SNAP; ++sy) {
                for (int sx = 0; sx < SNAP; ++sx) {
                    int lx = sx - 1, ly = sy - 1, lz = sz - 1;
                    int cx_off = 0, cy_off = 0, cz_off = 0;
                    int clx = lx, cly = ly, clz = lz;
                    if (lx < 0) { cx_off = -1; clx = CHUNK_SIZE_X - 1; }
                    else if (lx >= CHUNK_SIZE_X) { cx_off = 1; clx = 0; }
                    if (ly < 0) { cy_off = -1; cly = CHUNK_SIZE_Y - 1; }
                    else if (ly >= CHUNK_SIZE_Y) { cy_off = 1; cly = 0; }
                    if (lz < 0) { cz_off = -1; clz = CHUNK_SIZE_Z - 1; }
                    else if (lz >= CHUNK_SIZE_Z) { cz_off = 1; clz = 0; }

                    const int idx = ((cz_off + 1) * 3 + (cy_off + 1)) * 3 + (cx_off + 1);
                    uint8_t v = packVoxel(BlockType::Air);
                    if (neighbors[idx]) v = neighbors[idx]->getRaw(clx, cly, clz);
                    (*snap)[sx + SNAP * (sz + SNAP * sy)] = v;
                }
            }
        }
    }

    inFlightMesh_.emplace(coord, pool_->enqueue([this, coord, snap, bx, by, bz]() {
        WorldVoxelSampler sampler = [snap, bx, by, bz](int wx, int wy, int wz) -> uint8_t {
            const int sx = wx - bx + 1;
            const int sy = wy - by + 1;
            const int sz = wz - bz + 1;
            if ((unsigned)sx >= 18u || (unsigned)sy >= 18u || (unsigned)sz >= 18u) {
                return packVoxel(BlockType::Air);
            }
            return (*snap)[sx + 18 * (sz + 18 * sy)];
        };

        Chunk coordHolder(coord.x, coord.y, coord.z);
        return buildGreedyChunkMesh(coordHolder, sampler);
    }));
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

void World::drainCompletedGens() {
    std::vector<ChunkCoord> done;
    std::vector<std::pair<ChunkCoord, Chunk>> results;

    for (auto& [coord, fut] : inFlightGen_) {
        if (fut.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) continue;
        results.emplace_back(coord, fut.get());
        done.push_back(coord);
    }
    for (const auto& c : done) inFlightGen_.erase(c);
    if (results.empty()) return;

    std::unique_lock lock(chunksMutex_);
    for (auto& [coord, chunk] : results) {
        if (chunks_.find(coord) != chunks_.end()) continue;

        const uint32_t slot = slots_.acquire(coord);
        if (slot == ChunkSlotAllocator::INVALID_SLOT) continue;

        ChunkEntry entry;
        entry.chunk = std::move(chunk);
        entry.slotIndex = slot;
        chunks_.emplace(coord, std::move(entry));

        dirtyChunks_.insert(coord);

        static const int kDx[6] = {-1, 1, 0, 0, 0, 0};
        static const int kDy[6] = {0, 0, -1, 1, 0, 0};
        static const int kDz[6] = {0, 0, 0, 0, -1, 1};
        for (int d = 0; d < 6; ++d) {
            ChunkCoord ncoord{coord.x + kDx[d], coord.y + kDy[d], coord.z + kDz[d]};
            if (chunks_.find(ncoord) != chunks_.end()) {
                dirtyChunks_.insert(ncoord);
            }
        }
    }
}

void World::drainCompletedMeshes() {
    std::vector<ChunkCoord> done;
    std::vector<std::pair<ChunkCoord, ChunkMeshData>> results;

    for (auto& [coord, fut] : inFlightMesh_) {
        if (fut.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) continue;
        results.emplace_back(coord, fut.get());
        done.push_back(coord);
    }
    for (const auto& c : done) inFlightMesh_.erase(c);
    if (results.empty()) return;

    std::unique_lock lock(chunksMutex_);
    for (auto& [coord, mesh] : results) {
        auto it = chunks_.find(coord);
        if (it == chunks_.end()) continue;

        const uint32_t oldQuads = static_cast<uint32_t>(it->second.mesh.quads.size());
        const uint32_t newQuads = static_cast<uint32_t>(mesh.quads.size());
        it->second.mesh = std::move(mesh);

        ChunkMeshUpdate update;
        update.slotIndex = it->second.slotIndex;
        update.coord = coord;
        update.mesh = it->second.mesh;
        pendingUpdates_.push_back(std::move(update));

        if (newQuads > oldQuads) totalQuads_.fetch_add(newQuads - oldQuads, std::memory_order_relaxed);
        else                     totalQuads_.fetch_sub(oldQuads - newQuads, std::memory_order_relaxed);
    }
}

void World::unloadChunk(const ChunkCoord& coord) {
    uint32_t slot = ChunkSlotAllocator::INVALID_SLOT;
    {
        std::unique_lock lock(chunksMutex_);
        auto it = chunks_.find(coord);
        if (it == chunks_.end()) return;
        slot = it->second.slotIndex;
        totalQuads_.fetch_sub(
            static_cast<uint32_t>(it->second.mesh.quads.size()),
            std::memory_order_relaxed);
        chunks_.erase(it);
    }
    slots_.release(coord);

    ChunkMeshUpdate clearUpdate;
    clearUpdate.slotIndex = slot;
    clearUpdate.coord = coord;
    pendingUpdates_.push_back(std::move(clearUpdate));
}

void World::queueChunkStreaming(const glm::ivec3& newCenter) {
    std::vector<ChunkCoord> unloadList;
    {
        std::shared_lock lock(chunksMutex_);
        for (const auto& [coord, entry] : chunks_) {
            const int hDist = std::max(
                std::abs(coord.x - newCenter.x),
                std::abs(coord.z - newCenter.z));
            if (hDist > viewRadius_ + UNLOAD_HYSTERESIS) unloadList.push_back(coord);
        }
    }
    for (const auto& c : unloadList) unloadChunk(c);

    pendingGenQueue_.clear();

    for (int dz = -viewRadius_; dz <= viewRadius_; ++dz) {
        for (int dx = -viewRadius_; dx <= viewRadius_; ++dx) {
            const int cx = newCenter.x + dx;
            const int cz = newCenter.z + dz;
            const int baseX = cx * CHUNK_SIZE_X;
            const int baseZ = cz * CHUNK_SIZE_Z;

            int minH = WORLD_MAX_Y, maxH = 0;
            for (int sz = 0; sz < 8; ++sz) {
                for (int sx = 0; sx < 8; ++sx) {
                    const int px = baseX + (sx * (CHUNK_SIZE_X - 1)) / 7;
                    const int pz = baseZ + (sz * (CHUNK_SIZE_Z - 1)) / 7;
                    const auto cl = climate_->sample(static_cast<float>(px), static_cast<float>(pz));
                    const int h = terrainGen_->heightAt(static_cast<float>(px), static_cast<float>(pz), cl);
                    minH = std::min(minH, h);
                    maxH = std::max(maxH, h);
                }
            }
            minH -= 32;
            maxH += 48;

            for (int cy = 0; cy < WORLD_CHUNKS_Y; ++cy) {
                const int chunkYMin = cy * CHUNK_SIZE_Y;
                if (chunkYMin > maxH) break;

                const ChunkCoord coord{cx, cy, cz};

                {
                    std::shared_lock lock(chunksMutex_);
                    if (chunks_.find(coord) != chunks_.end()) continue;
                }
                if (inFlightGen_.find(coord) != inFlightGen_.end()) continue;

                pendingGenQueue_.push_back(coord);
            }
        }
    }

    std::sort(pendingGenQueue_.begin(), pendingGenQueue_.end(),
        [center = newCenter](const ChunkCoord& a, const ChunkCoord& b) {
            const int da = (a.x - center.x) * (a.x - center.x)
                         + (a.z - center.z) * (a.z - center.z);
            const int db = (b.x - center.x) * (b.x - center.x)
                         + (b.z - center.z) * (b.z - center.z);
            if (da != db) return da < db;
            return a.y < b.y;
        });
}

void World::update(const glm::vec3& cameraPos) {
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
        queueChunkStreaming(newCenter);
        lastStreamCenter_ = newCenter;
    }

    int genCount = 0;
    while (!pendingGenQueue_.empty() && genCount < MAX_GEN_PER_FRAME) {
        const ChunkCoord coord = pendingGenQueue_.front();
        pendingGenQueue_.pop_front();

        {
            std::shared_lock lock(chunksMutex_);
            if (chunks_.find(coord) != chunks_.end()) continue;
        }
        if (inFlightGen_.find(coord) != inFlightGen_.end()) continue;

        enqueueGenerate(coord);
        ++genCount;
    }

    if (!dirtyChunks_.empty()) {
        int meshCount = 0;
        std::vector<ChunkCoord> remain;
        remain.reserve(dirtyChunks_.size());
        {
            std::shared_lock lock(chunksMutex_);
            for (const auto& coord : dirtyChunks_) {
                if (meshCount >= MAX_MESH_PER_FRAME) {
                    remain.push_back(coord);
                    continue;
                }
                if (inFlightMesh_.find(coord) != inFlightMesh_.end()) {
                    remain.push_back(coord);
                    continue;
                }
                if (chunks_.find(coord) == chunks_.end()) continue;
                enqueueMesh(coord);
                ++meshCount;
            }
        }
        dirtyChunks_.clear();
        for (const auto& c : remain) dirtyChunks_.insert(c);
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

}
