#include "world/world.hpp"
#include "world/mesher.hpp"

#include <algorithm>
#include <cmath>
#include <thread>

namespace world {

namespace {
uint32_t computeMaxSlots(int viewRadius) {
    const int d = 2 * viewRadius + 1;
    return static_cast<uint32_t>(d * d * 2);
}
}

World::World(int viewRadius)
    : viewRadius_(std::max(1, viewRadius)),
      slots_(computeMaxSlots(std::max(1, viewRadius))) {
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

void World::generateChunkTerrainStatic(Chunk& chunk) {
    const int baseX = chunk.chunkX() * CHUNK_SIZE_X;
    const int baseZ = chunk.chunkZ() * CHUNK_SIZE_Z;

    for (int lz = 0; lz < CHUNK_SIZE_Z; ++lz) {
        for (int lx = 0; lx < CHUNK_SIZE_X; ++lx) {
            const float wx = static_cast<float>(baseX + lx);
            const float wz = static_cast<float>(baseZ + lz);

            const float h1 = std::sin(wx * 0.14f) * std::cos(wz * 0.14f) * 3.0f;
            const float h2 = std::sin((wx + wz) * 0.06f) * 2.0f;
            const int height = std::clamp(
                static_cast<int>(std::floor(6.0f + h1 + h2)),
                1, CHUNK_SIZE_Y - 1);

            for (int ly = 0; ly <= height; ++ly) {
                if (ly == height) chunk.setBlock(lx, ly, lz, BlockType::Grass);
                else if (ly >= height - 2) chunk.setBlock(lx, ly, lz, BlockType::Dirt);
                else chunk.setBlock(lx, ly, lz, BlockType::Stone);
            }
            if ((baseX + lx) == 8 && (baseZ + lz) == 8 && height + 2 < CHUNK_SIZE_Y) {
                chunk.setBlock(lx, height + 2, lz, BlockType::Glowstone, FLAG_EMISSIVE);
            }
        }
    }
}

void World::enqueueGenerate(const ChunkCoord& coord) {
    inFlightGen_.emplace(coord, pool_->enqueue([coord]() {
        Chunk chunk(coord.x, coord.y, coord.z);
        generateChunkTerrainStatic(chunk);
        return chunk;
    }));
}

void World::enqueueMesh(const ChunkCoord& coord) {
    inFlightMesh_.emplace(coord, pool_->enqueue([this, coord]() {
        std::shared_lock lock(chunksMutex_);
        auto it = chunks_.find(coord);
        if (it == chunks_.end()) return ChunkMeshData{};
        return buildGreedyChunkMesh(it->second.chunk, [this](int wx, int wy, int wz) {
            return sampleWorldVoxel(wx, wy, wz);
        });
    }));
}

uint8_t World::sampleWorldVoxel(int wx, int wy, int wz) const {
    if (wy < 0 || wy >= CHUNK_SIZE_Y) return packVoxel(BlockType::Air);
    const int cx = floorDiv(wx, CHUNK_SIZE_X);
    const int cy = floorDiv(wy, CHUNK_SIZE_Y);
    const int cz = floorDiv(wz, CHUNK_SIZE_Z);
    if (cy != 0) return packVoxel(BlockType::Air);

    const ChunkCoord key{cx, cy, cz};
    auto it = chunks_.find(key);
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
    if (wy < 0 || wy >= CHUNK_SIZE_Y) return false;
    const int cx = floorDiv(wx, CHUNK_SIZE_X);
    const int cy = floorDiv(wy, CHUNK_SIZE_Y);
    const int cz = floorDiv(wz, CHUNK_SIZE_Z);
    if (cy != 0) return false;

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
    if (lx == 0) markDirtyAndNeighbors({cx - 1, cy, cz});
    if (lx == CHUNK_SIZE_X - 1) markDirtyAndNeighbors({cx + 1, cy, cz});
    if (lz == 0) markDirtyAndNeighbors({cx, cy, cz - 1});
    if (lz == CHUNK_SIZE_Z - 1) markDirtyAndNeighbors({cx, cy, cz + 1});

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
        ChunkEntry entry;
        entry.chunk = std::move(chunk);
        entry.slotIndex = slots_.acquire(coord);
        chunks_.emplace(coord, std::move(entry));

        dirtyChunks_.insert(coord);
        for (int dx = -1; dx <= 1; ++dx)
            for (int dy = -1; dy <= 1; ++dy)
                for (int dz = -1; dz <= 1; ++dz)
                    if (dx || dy || dz)
                        dirtyChunks_.insert({coord.x + dx, coord.y + dy, coord.z + dz});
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

    for (auto& [coord, mesh] : results) {
        std::shared_lock lock(chunksMutex_);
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
        else totalQuads_.fetch_sub(oldQuads - newQuads, std::memory_order_relaxed);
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
            glm::ivec3 rel{coord.x - newCenter.x, coord.y - newCenter.y, coord.z - newCenter.z};
            int cheb = std::max({std::abs(rel.x), std::abs(rel.y), std::abs(rel.z)});
            if (cheb > viewRadius_ + UNLOAD_HYSTERESIS) unloadList.push_back(coord);
        }
    }
    for (const auto& c : unloadList) unloadChunk(c);

    // TODO(Y-axis): outer loop over dy when height streaming is enabled.
    for (int dz = -viewRadius_; dz <= viewRadius_; ++dz) {
        for (int dx = -viewRadius_; dx <= viewRadius_; ++dx) {
            ChunkCoord coord{newCenter.x + dx, 0, newCenter.z + dz};

            {
                std::shared_lock lock(chunksMutex_);
                if (chunks_.find(coord) != chunks_.end()) continue;
            }
            if (inFlightGen_.find(coord) != inFlightGen_.end()) continue;
            enqueueGenerate(coord);
        }
    }
}

void World::update(const glm::vec3& cameraPos) {
    drainCompletedGens();
    drainCompletedMeshes();

    glm::ivec3 newCenter{
        floorDiv(static_cast<int>(std::floor(cameraPos.x)), CHUNK_SIZE_X),
        floorDiv(static_cast<int>(std::floor(cameraPos.y)), CHUNK_SIZE_Y),
        floorDiv(static_cast<int>(std::floor(cameraPos.z)), CHUNK_SIZE_Z)
    };

    bool firstFill = false;
    {
        std::shared_lock lock(chunksMutex_);
        firstFill = chunks_.empty();
    }
    const bool moved = (newCenter != centerChunk_);

    if (firstFill || moved) {
        queueChunkStreaming(newCenter);
        centerChunk_ = newCenter;
    }

    std::vector<ChunkCoord> toMesh;
    toMesh.reserve(dirtyChunks_.size());
    for (const auto& coord : dirtyChunks_) {
        if (inFlightMesh_.find(coord) != inFlightMesh_.end()) continue;
        std::shared_lock lock(chunksMutex_);
        if (chunks_.find(coord) == chunks_.end()) continue;
        toMesh.push_back(coord);
    }
    dirtyChunks_.clear();
    for (const auto& c : toMesh) enqueueMesh(c);
}

size_t World::totalChunkCount() const {
    std::shared_lock lock(chunksMutex_);
    return chunks_.size();
}

}
