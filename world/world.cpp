#include "world/world.hpp"
#include "world/mesher.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <future>
#include <thread>

namespace world {

World::World(int radiusChunksX, int radiusChunksZ)
    : radiusX_(std::max(0, radiusChunksX)),
      radiusZ_(std::max(0, radiusChunksZ)) {
    gridWidth_ = 2 * radiusX_ + 1;
    gridDepth_ = 2 * radiusZ_ + 1;
    const size_t total = static_cast<size_t>(gridWidth_) * static_cast<size_t>(gridDepth_);

    chunks_.reserve(total);
    for (int gz = 0; gz < gridDepth_; ++gz) {
        for (int gx = 0; gx < gridWidth_; ++gx) {
            const int cx = gx - radiusX_;
            const int cz = gz - radiusZ_;
            chunks_.emplace_back(cx, 0, cz);
        }
    }
    meshes_.resize(total);
    quadOffsets_.resize(total, 0);

    const unsigned int hw = std::thread::hardware_concurrency();
    const size_t threadCount = std::max<size_t>(1, hw == 0 ? 1 : hw);
    pool_ = std::make_unique<ThreadPool>(threadCount);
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

void World::generateChunkTerrain(Chunk& chunk) {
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
                if (ly == height) {
                    chunk.setBlock(lx, ly, lz, BlockType::Grass);
                } else if (ly >= height - 2) {
                    chunk.setBlock(lx, ly, lz, BlockType::Dirt);
                } else {
                    chunk.setBlock(lx, ly, lz, BlockType::Stone);
                }
            }
            if ((baseX + lx) == 8 && (baseZ + lz) == 8 && height + 2 < CHUNK_SIZE_Y) {
                chunk.setBlock(lx, height + 2, lz, BlockType::Glowstone, FLAG_EMISSIVE);
            }
        }
    }
}

void World::generateTerrain() {
    std::vector<std::future<void>> futures;
    futures.reserve(chunks_.size());
    for (size_t i = 0; i < chunks_.size(); ++i) {
        futures.push_back(pool_->enqueue([this, i] {
            generateChunkTerrain(chunks_[i]);
        }));
    }
    for (auto& f : futures) f.get();
}

uint8_t World::sampleWorldVoxel(int wx, int wy, int wz) const {
    if (wy < 0 || wy >= CHUNK_SIZE_Y) {
        return packVoxel(BlockType::Air);
    }
    const int cx = floorDiv(wx, CHUNK_SIZE_X);
    const int cy = floorDiv(wy, CHUNK_SIZE_Y);
    const int cz = floorDiv(wz, CHUNK_SIZE_Z);
    if (cy != 0) {
        return packVoxel(BlockType::Air);
    }
    const int gx = cx + radiusX_;
    const int gz = cz + radiusZ_;
    if (gx < 0 || gx >= gridWidth_ || gz < 0 || gz >= gridDepth_) {
        return packVoxel(BlockType::Air);
    }
    const int lx = floorMod(wx, CHUNK_SIZE_X);
    const int ly = floorMod(wy, CHUNK_SIZE_Y);
    const int lz = floorMod(wz, CHUNK_SIZE_Z);
    return chunks_[indexOf(gx, gz)].getRaw(lx, ly, lz);
}

void World::meshChunk(size_t index) {
    Chunk& chunk = chunks_[index];
    meshes_[index] = buildGreedyChunkMesh(
        chunk,
        [this](int wx, int wy, int wz) { return sampleWorldVoxel(wx, wy, wz); });
}

void World::rebuildDirtyMeshes() {
    std::vector<std::future<void>> futures;
    futures.reserve(chunks_.size());
    for (size_t i = 0; i < chunks_.size(); ++i) {
        futures.push_back(pool_->enqueue([this, i] { meshChunk(i); }));
    }
    for (auto& f : futures) f.get();

    recomputeQuadOffsets();
}

void World::recomputeQuadOffsets() {
    totalQuads_ = 0;
    for (size_t i = 0; i < meshes_.size(); ++i) {
        quadOffsets_[i] = totalQuads_;
        totalQuads_ += static_cast<uint32_t>(meshes_[i].quads.size());
    }
}

size_t World::totalChunkCount() const {
    return chunks_.size();
}

size_t World::totalQuadCount() const {
    return totalQuads_;
}

const ChunkMeshData& World::meshFor(const ChunkCoord& coord) const {
    static const ChunkMeshData kEmpty{};
    const int gx = coord.x + radiusX_;
    const int gz = coord.z + radiusZ_;
    if (gx < 0 || gx >= gridWidth_ || gz < 0 || gz >= gridDepth_) {
        return kEmpty;
    }
    return meshes_[indexOf(gx, gz)];
}

uint32_t World::getQuadOffset(const ChunkCoord& coord) const {
    const int gx = coord.x + radiusX_;
    const int gz = coord.z + radiusZ_;
    if (gx < 0 || gx >= gridWidth_ || gz < 0 || gz >= gridDepth_) {
        return 0;
    }
    return quadOffsets_[indexOf(gx, gz)];
}

std::vector<ChunkGPUInfo> World::getChunkGPUInfos() const {
    std::vector<ChunkGPUInfo> infos;
    infos.reserve(chunks_.size());

    for (size_t i = 0; i < chunks_.size(); ++i) {
        const Chunk& c = chunks_[i];
        glm::vec4 bMin(
            static_cast<float>(c.chunkX() * CHUNK_SIZE_X),
            static_cast<float>(c.chunkY() * CHUNK_SIZE_Y),
            static_cast<float>(c.chunkZ() * CHUNK_SIZE_Z),
            0.0f);
        glm::vec4 bMax = bMin + glm::vec4(
            static_cast<float>(CHUNK_SIZE_X),
            static_cast<float>(CHUNK_SIZE_Y),
            static_cast<float>(CHUNK_SIZE_Z), 0.0f);

        ChunkGPUInfo info;
        info.aabbMin = bMin;
        info.aabbMax = bMax;
        info.offsetCount = glm::uvec4(
            quadOffsets_[i],
            static_cast<uint32_t>(meshes_[i].quads.size()), 0, 0);
        infos.push_back(info);
    }
    return infos;
}

}
