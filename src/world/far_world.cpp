#include "world/far_world.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace world {

FarWorld::FarWorld(uint64_t seed) {
    climate_ = std::make_unique<gen::ClimateSampler>(seed);
    terrainGen_ = std::make_unique<gen::TerrainGenerator>(seed);
    initFreeSlots();
}

FarWorld::~FarWorld() = default;

void FarWorld::initFreeSlots() {
    freeSlots_.reserve(MAX_FAR_SLOTS);
    for (uint32_t i = 0; i < MAX_FAR_SLOTS; ++i) freeSlots_.push_back(i);
}

uint32_t FarWorld::allocSlot() {
    if (freeSlots_.empty()) return UINT32_MAX;
    uint32_t s = freeSlots_.back();
    freeSlots_.pop_back();
    return s;
}

void FarWorld::freeSlot(uint32_t slot) {
    freeSlots_.push_back(slot);
}

int FarWorld::computeLod(int cx, int cz, int pcx, int pcz,
                         float fovDegrees, uint32_t screenHeight) const
{
    const float dx = static_cast<float>(cx - pcx) * static_cast<float>(CHUNK_SIZE_X);
    const float dz = static_cast<float>(cz - pcz) * static_cast<float>(CHUNK_SIZE_Z);
    const float dist = std::max(1.0f, std::sqrt(dx * dx + dz * dz));

    const float halfH = static_cast<float>(screenHeight) * 0.5f;
    const float tanHalfFov = std::tan(fovDegrees * 0.5f * 3.14159265f / 180.0f);
    if (tanHalfFov < 1e-4f) return -1;

    const float pxPerBlock = halfH / (dist * tanHalfFov);
    const float chunkPx = static_cast<float>(CHUNK_SIZE_X) * pxPerBlock;

    if (chunkPx >= 48.0f) return 0;
    if (chunkPx >= 16.0f) return 1;
    if (chunkPx >= 6.0f)  return 2;
    if (chunkPx >= 3.0f)  return 3;
    if (chunkPx >= 1.5f)  return 4;
    return -1;
}

void FarWorld::rebuildMissingQueue(int pcx, int pcz, float fovDegrees, uint32_t screenHeight) {
    missingQueue_.clear();
    for (int dz = -MAX_RADIUS; dz <= MAX_RADIUS; ++dz) {
        for (int dx = -MAX_RADIUS; dx <= MAX_RADIUS; ++dx) {
            const int dist = std::max(std::abs(dx), std::abs(dz));
            if (dist <= NEAR_RADIUS) continue;

            const int cx = pcx + dx;
            const int cz = pcz + dz;
            ColumnKey k{cx, cz};
            if (active_.find(k) != active_.end()) continue;
            if (isNearCovered(cx, cz)) continue;

            const int lod = computeLod(cx, cz, pcx, pcz, fovDegrees, screenHeight);
            if (lod < 0) continue;

            missingQueue_.push_back(k);
        }
    }
    std::sort(missingQueue_.begin(), missingQueue_.end(),
        [pcx, pcz](const ColumnKey& a, const ColumnKey& b) {
            int da = std::max(std::abs(a.cx - pcx), std::abs(a.cz - pcz));
            int db = std::max(std::abs(b.cx - pcx), std::abs(b.cz - pcz));
            return da < db;
        });
    std::reverse(missingQueue_.begin(), missingQueue_.end());
}

void FarWorld::generateColumn(int cx, int cz, int lod) {
    const int res  = 16 >> lod;
    const int step = 1 << lod;
    const int gridRes = res + 2;

    const int baseX = cx * CHUNK_SIZE_X;
    const int baseZ = cz * CHUNK_SIZE_Z;

    std::vector<uint16_t> gridH(static_cast<size_t>(gridRes) * gridRes);
    std::vector<BlockType> gridTop(static_cast<size_t>(gridRes) * gridRes, BlockType::Stone);
    std::vector<BlockType> gridFill(static_cast<size_t>(gridRes) * gridRes, BlockType::Stone);

    for (int gz = 0; gz < gridRes; ++gz) {
        for (int gx = 0; gx < gridRes; ++gx) {
            const int wx = baseX + gx * step;
            const int wz = baseZ + gz * step;

            const gen::Climate climate = climate_->sample(static_cast<float>(wx), static_cast<float>(wz));
            int h = terrainGen_->heightAt(static_cast<float>(wx), static_cast<float>(wz), climate);
            h = std::clamp(h, 1, WORLD_MAX_Y - 1);

            const gen::Biome biome = gen::classifyBiome(climate);

            BlockType top = BlockType::Stone;
            BlockType fill = BlockType::Stone;
            terrainGen_->getSurfaceBlocks(biome, top, fill);
            if (top == BlockType::Air) top = BlockType::Stone;
            if (fill == BlockType::Air) fill = BlockType::Stone;

            if (biome == gen::Biome::DeepOcean || biome == gen::Biome::Ocean ||
                biome == gen::Biome::Beach || biome == gen::Biome::River) {
                top = BlockType::Sand;
                fill = BlockType::Sand;
            }

            const size_t idx = static_cast<size_t>(gz) * gridRes + gx;
            gridH[idx] = static_cast<uint16_t>(h);
            gridTop[idx] = top;
            gridFill[idx] = fill;
        }
    }

    if (lod >= 1 && gridRes >= 3) {
        std::vector<uint16_t> smoothed = gridH;
        for (int gz = 1; gz < gridRes - 1; ++gz) {
            for (int gx = 1; gx < gridRes - 1; ++gx) {
                const size_t i = static_cast<size_t>(gz) * gridRes + gx;
                float sum = static_cast<float>(gridH[i]) * 2.0f;
                sum += gridH[i - 1] + gridH[i + 1] + gridH[i - gridRes] + gridH[i + gridRes];
                smoothed[i] = static_cast<uint16_t>(std::round(sum / 6.0f));
            }
        }
        gridH = std::move(smoothed);
    }

    auto mesh = std::make_shared<FarMeshData>(
        buildFarColumnMesh(gridH.data(), gridTop.data(), gridFill.data(), res, step));

    const bool hasWater = mesh->waterCount > 0;
    ColumnKey key{cx, cz};
    auto it = active_.find(key);
    uint32_t slot;
    if (it != active_.end()) {
        slot = it->second.slot;
        it->second.lod = lod;
        it->second.waterSuppressed = isNearWater(cx, cz) || isNearCovered(cx, cz);
        it->second.hasWater = hasWater;
    } else {
        slot = allocSlot();
        if (slot == UINT32_MAX) return;
        active_[key] = ActiveColumn{slot, lod, isNearWater(cx, cz) || isNearCovered(cx, cz), hasWater};
    }

    FarChunkUpdate upd;
    upd.slot = slot;
    upd.cx = cx;
    upd.cz = cz;
    upd.mesh = std::move(mesh);
    upd.waterSuppressed = isNearWater(cx, cz) || isNearCovered(cx, cz);
    pendingUpdates_.push_back(std::move(upd));
}

void FarWorld::setNearCovered(int cx, int cz) {
    nearCovered_.insert((static_cast<uint64_t>(static_cast<uint32_t>(cx)) << 32) |
                        static_cast<uint32_t>(cz));
}

void FarWorld::clearNearCovered() {
    nearCovered_.clear();
    nearWater_.clear();
}

void FarWorld::setNearWater(int cx, int cz) {
    nearWater_.insert((static_cast<uint64_t>(static_cast<uint32_t>(cx)) << 32) |
                      static_cast<uint32_t>(cz));
}

bool FarWorld::isNearWater(int cx, int cz) const {
    const uint64_t packed =
        (static_cast<uint64_t>(static_cast<uint32_t>(cx)) << 32) |
        static_cast<uint32_t>(cz);
    return nearWater_.find(packed) != nearWater_.end();
}

bool FarWorld::isNearCovered(int cx, int cz) const {
    const uint64_t packed =
        (static_cast<uint64_t>(static_cast<uint32_t>(cx)) << 32) |
        static_cast<uint32_t>(cz);
    return nearCovered_.find(packed) != nearCovered_.end();
}

bool FarWorld::farColumnHasWater(int cx, int cz) const {
    ColumnKey k{cx, cz};
    auto it = active_.find(k);
    return it != active_.end() && it->second.hasWater;
}

void FarWorld::markColumnDirty(int cx, int cz) {
    ColumnKey k{cx, cz};
    auto it = active_.find(k);
    if (it == active_.end()) return;
    const bool suppressed = isNearWater(cx, cz) || isNearCovered(cx, cz);
    if (it->second.waterSuppressed == suppressed) return;
    it->second.waterSuppressed = suppressed;
    missingQueue_.push_back(k);
}

void FarWorld::beginNearUpdate() {
    prevNearCovered_ = std::move(nearCovered_);
    prevNearWater_ = std::move(nearWater_);
    nearCovered_.clear();
    nearWater_.clear();
}

void FarWorld::endNearUpdate() {
    auto removeCovered = [this](const std::unordered_set<uint64_t>& prev,
                                const std::unordered_set<uint64_t>& cur) {
        for (uint64_t p : cur) {
            if (prev.find(p) != prev.end()) continue;
            const int cx = static_cast<int>(static_cast<int32_t>(p >> 32));
            const int cz = static_cast<int>(static_cast<int32_t>(p & 0xFFFFFFFFu));
            ColumnKey k{cx, cz};
            auto it = active_.find(k);
            if (it != active_.end()) {
                FarChunkUpdate upd;
                upd.slot = it->second.slot;
                upd.cx = cx;
                upd.cz = cz;
                upd.mesh = nullptr;
                pendingUpdates_.push_back(std::move(upd));
                freeSlot(it->second.slot);
                active_.erase(it);
            }
        }
    };
    auto regenUncovered = [this](const std::unordered_set<uint64_t>& prev,
                                 const std::unordered_set<uint64_t>& cur) {
        for (uint64_t p : prev) {
            if (cur.find(p) != cur.end()) continue;
            const int cx = static_cast<int>(static_cast<int32_t>(p >> 32));
            const int cz = static_cast<int>(static_cast<int32_t>(p & 0xFFFFFFFFu));
            markColumnDirty(cx, cz);
        }
    };
    removeCovered(prevNearCovered_, nearCovered_);
    regenUncovered(prevNearCovered_, nearCovered_);
    regenUncovered(prevNearWater_, nearWater_);
    prevNearCovered_.clear();
    prevNearWater_.clear();
}

void FarWorld::update(int pcx, int pcz,
                      float timeBudgetMs,
                      float fovDegrees, uint32_t screenHeight)
{
    const bool changed =
        (pcx != lastPCX_) || (pcz != lastPCZ_) ||
        (std::abs(fovDegrees - lastFov_) > 0.01f) ||
        (screenHeight != lastScreenH_);

    if (changed) {
        lastPCX_ = pcx;
        lastPCZ_ = pcz;
        lastFov_ = fovDegrees;
        lastScreenH_ = screenHeight;

        std::vector<ColumnKey> toRemove;
        toRemove.reserve(active_.size());

        for (const auto& [k, info] : active_) {
            const int dist = std::max(std::abs(k.cx - pcx), std::abs(k.cz - pcz));
            if (dist > MAX_RADIUS + 2) {
                toRemove.push_back(k);
                continue;
            }
            if (computeLod(k.cx, k.cz, pcx, pcz, fovDegrees, screenHeight) < 0) {
                toRemove.push_back(k);
            }
        }

        for (const auto& k : toRemove) {
            auto it = active_.find(k);
            if (it != active_.end()) {
                FarChunkUpdate upd;
                upd.slot = it->second.slot;
                upd.cx = k.cx;
                upd.cz = k.cz;
                upd.mesh = nullptr;
                pendingUpdates_.push_back(std::move(upd));
                freeSlot(it->second.slot);
                active_.erase(it);
            }
        }

        rebuildMissingQueue(pcx, pcz, fovDegrees, screenHeight);

        for (auto& [k, info] : active_) {
            const int newLod = computeLod(k.cx, k.cz, pcx, pcz, fovDegrees, screenHeight);
            if (newLod >= 0 && newLod != info.lod) {
                info.lod = newLod;
                missingQueue_.push_back(k);
            }
        }
    }

    const auto start = std::chrono::steady_clock::now();
    while (!missingQueue_.empty()) {
        const auto now = std::chrono::steady_clock::now();
        const float elapsedMs =
            std::chrono::duration<float, std::milli>(now - start).count();
        if (elapsedMs >= timeBudgetMs) break;

        ColumnKey k = missingQueue_.back();
        missingQueue_.pop_back();

        const int lod = computeLod(k.cx, k.cz, pcx, pcz, fovDegrees, screenHeight);
        if (lod < 0) continue;

        generateColumn(k.cx, k.cz, lod);
    }
}

}
