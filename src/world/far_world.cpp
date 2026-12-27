#include "world/far_world.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <thread>

namespace world {

FarWorld::FarWorld(uint64_t seed) : cells_(MAX_FAR_SLOTS) {
    climate_ = std::make_unique<gen::ClimateSampler>(seed);
    terrainGen_ = std::make_unique<gen::TerrainGenerator>(seed);
    initScanOffsets();

    const unsigned int hw = std::thread::hardware_concurrency();
    const size_t workers = std::max<size_t>(1, hw / 4);
    pool_ = std::make_unique<ThreadPool>(workers);
}

FarWorld::~FarWorld() = default;

uint32_t FarWorld::cellIndex(int cx, int cz) {
    constexpr uint32_t mask = GRID_SIZE - 1;
    return (static_cast<uint32_t>(cx) & mask) + (static_cast<uint32_t>(cz) & mask) * GRID_SIZE;
}

uint64_t FarWorld::packColumn(int cx, int cz) {
    return (static_cast<uint64_t>(static_cast<uint32_t>(cx)) << 32) |
           static_cast<uint32_t>(cz);
}

void FarWorld::initScanOffsets() {
    for (int r = NEAR_RADIUS + 1; r <= MAX_RADIUS; ++r) {
        for (int i = -r; i < r; ++i) {
            scanOffsets_.push_back({i, -r});
            scanOffsets_.push_back({r, i});
            scanOffsets_.push_back({-i, r});
            scanOffsets_.push_back({-r, -i});
        }
    }
}

void FarWorld::updateLodLimits(float fovDegrees, uint32_t screenHeight) {
    constexpr std::array<float, LOD_COUNT> minChunkPixels{48.0f, 16.0f, 6.0f, 3.0f, 1.5f};
    const float halfH = static_cast<float>(screenHeight) * 0.5f;
    const float tanHalfFov = std::max(1e-4f, std::tan(fovDegrees * 0.5f * 3.14159265f / 180.0f));

    for (int i = 0; i < LOD_COUNT; ++i) {
        const float chunks = halfH / (minChunkPixels[i] * tanHalfFov);
        lodLimits_[i] = chunks * chunks;
    }
}

int FarWorld::lodForDistance(float distSq) const {
    for (int i = 0; i < LOD_COUNT; ++i) {
        if (distSq <= lodLimits_[i]) return i;
    }
    return -1;
}

int FarWorld::desiredLod(int cx, int cz, int currentLod) const {
    const float dx = static_cast<float>(cx - lastPCX_);
    const float dz = static_cast<float>(cz - lastPCZ_);
    const float distSq = dx * dx + dz * dz;
    const int target = lodForDistance(distSq);

    if (currentLod < 0 || target == currentLod) return target;
    if (lodForDistance(distSq * 0.81f) == currentLod) return currentLod;
    if (lodForDistance(distSq * 1.21f) == currentLod) return currentLod;
    return target;
}

bool FarWorld::inRange(int cx, int cz) const {
    return std::max(std::abs(cx - lastPCX_), std::abs(cz - lastPCZ_)) <= MAX_RADIUS;
}

std::shared_ptr<FarMeshData> FarWorld::buildColumn(int cx, int cz, int lod) const {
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

    return std::make_shared<FarMeshData>(
        buildFarColumnMesh(gridH.data(), gridTop.data(), gridFill.data(), res, step));
}

void FarWorld::submitColumn(int cx, int cz, int lod) {
    cells_[cellIndex(cx, cz)].inFlight = true;
    ++inFlightCount_;

    const ColumnKey key{cx, cz};
    pool_->submit([this, key, lod]() {
        auto mesh = buildColumn(key.cx, key.cz, lod);
        std::lock_guard<std::mutex> lock(completionMutex_);
        completed_.push_back({key, lod, std::move(mesh)});
    });
}

void FarWorld::applyCompleted() {
    {
        std::lock_guard<std::mutex> lock(completionMutex_);
        for (auto& result : completed_) ready_.push_back(std::move(result));
        completed_.clear();
    }

    int applied = 0;
    while (!ready_.empty() && applied < MAX_APPLY_PER_FRAME) {
        ColumnResult result = std::move(ready_.front());
        ready_.pop_front();

        const int cx = result.key.cx;
        const int cz = result.key.cz;
        const uint32_t index = cellIndex(cx, cz);
        Cell& cell = cells_[index];
        cell.inFlight = false;
        --inFlightCount_;

        if (!inRange(cx, cz) || isNearCovered(cx, cz)) continue;

        if (!cell.active) ++activeCount_;
        cell.active = true;
        cell.cx = cx;
        cell.cz = cz;
        cell.lod = result.lod;
        cell.waterSuppressed = isNearWater(cx, cz);
        cell.hasWater = result.mesh->waterCount > 0;

        FarChunkUpdate upd;
        upd.slot = index;
        upd.cx = cx;
        upd.cz = cz;
        upd.mesh = std::move(result.mesh);
        upd.waterSuppressed = cell.waterSuppressed;
        pendingUpdates_.push_back(std::move(upd));
        ++applied;
    }
}

void FarWorld::consider(int cx, int cz) {
    const Cell& cell = cells_[cellIndex(cx, cz)];
    if (cell.inFlight) return;

    const bool present = cell.active && cell.cx == cx && cell.cz == cz;
    const int lod = desiredLod(cx, cz, present ? cell.lod : -1);
    if (lod < 0) return;
    if (present && lod == cell.lod) return;
    if (!present && isNearCovered(cx, cz)) return;

    submitColumn(cx, cz, lod);
}

void FarWorld::scan(size_t& cursor) {
    int scanned = 0;
    while (cursor < scanOffsets_.size() && scanned < MAX_SCAN_PER_FRAME && inFlightCount_ < MAX_IN_FLIGHT) {
        const ColumnKey offset = scanOffsets_[cursor++];
        ++scanned;
        consider(lastPCX_ + offset.cx, lastPCZ_ + offset.cz);
    }
}

void FarWorld::dispatchJobs() {
    for (auto it = dirty_.begin(); it != dirty_.end() && inFlightCount_ < MAX_IN_FLIGHT;) {
        const int cx = static_cast<int>(static_cast<int32_t>(*it >> 32));
        const int cz = static_cast<int>(static_cast<int32_t>(*it & 0xFFFFFFFFu));
        const Cell& cell = cells_[cellIndex(cx, cz)];

        if (cell.inFlight) {
            ++it;
            continue;
        }

        if (inRange(cx, cz) && !isNearCovered(cx, cz)) {
            const bool present = cell.active && cell.cx == cx && cell.cz == cz;
            const int lod = desiredLod(cx, cz, present ? cell.lod : -1);
            if (lod >= 0) submitColumn(cx, cz, lod);
        }

        it = dirty_.erase(it);
    }

    scan(nearCursor_);

    if (cycleCursor_ >= scanOffsets_.size()) cycleCursor_ = 0;
    scan(cycleCursor_);
}

void FarWorld::removeColumn(int cx, int cz) {
    const uint32_t index = cellIndex(cx, cz);
    Cell& cell = cells_[index];
    if (!cell.active || cell.cx != cx || cell.cz != cz) return;

    FarChunkUpdate upd;
    upd.slot = index;
    upd.cx = cx;
    upd.cz = cz;
    upd.mesh = nullptr;
    pendingUpdates_.push_back(std::move(upd));

    cell.active = false;
    --activeCount_;
}

void FarWorld::sweepDistant() {
    for (uint32_t i = 0; i < MAX_SWEEP_PER_FRAME; ++i) {
        const Cell& cell = cells_[sweepCursor_];
        sweepCursor_ = (sweepCursor_ + 1) % MAX_FAR_SLOTS;

        if (!cell.active) continue;
        if (!inRange(cell.cx, cell.cz) || desiredLod(cell.cx, cell.cz, cell.lod) < 0) {
            removeColumn(cell.cx, cell.cz);
        }
    }
}

void FarWorld::setNearCovered(int cx, int cz) {
    nearCovered_.insert(packColumn(cx, cz));
}

void FarWorld::clearNearCovered() {
    nearCovered_.clear();
    nearWater_.clear();
}

void FarWorld::setNearWater(int cx, int cz) {
    nearWater_.insert(packColumn(cx, cz));
}

bool FarWorld::isNearWater(int cx, int cz) const {
    return nearWater_.find(packColumn(cx, cz)) != nearWater_.end();
}

bool FarWorld::isNearCovered(int cx, int cz) const {
    return nearCovered_.find(packColumn(cx, cz)) != nearCovered_.end();
}

bool FarWorld::farColumnHasWater(int cx, int cz) const {
    const Cell& cell = cells_[cellIndex(cx, cz)];
    return cell.active && cell.cx == cx && cell.cz == cz && cell.hasWater;
}

void FarWorld::markColumnDirty(int cx, int cz) {
    Cell& cell = cells_[cellIndex(cx, cz)];
    if (cell.active && cell.cx == cx && cell.cz == cz) {
        const bool suppressed = isNearWater(cx, cz) || isNearCovered(cx, cz);
        if (cell.waterSuppressed == suppressed) return;
        cell.waterSuppressed = suppressed;
    }
    dirty_.insert(packColumn(cx, cz));
}

void FarWorld::beginNearUpdate() {
    prevNearCovered_ = std::move(nearCovered_);
    prevNearWater_ = std::move(nearWater_);
    nearCovered_.clear();
    nearWater_.clear();
}

void FarWorld::endNearUpdate() {
    for (uint64_t p : nearCovered_) {
        if (prevNearCovered_.count(p)) continue;
        const int cx = static_cast<int>(static_cast<int32_t>(p >> 32));
        const int cz = static_cast<int>(static_cast<int32_t>(p & 0xFFFFFFFFu));
        removeColumn(cx, cz);
    }

    auto regenUncovered = [this](const std::unordered_set<uint64_t>& prev,
                                 const std::unordered_set<uint64_t>& cur) {
        for (uint64_t p : prev) {
            if (cur.find(p) != cur.end()) continue;
            const int cx = static_cast<int>(static_cast<int32_t>(p >> 32));
            const int cz = static_cast<int>(static_cast<int32_t>(p & 0xFFFFFFFFu));
            markColumnDirty(cx, cz);
        }
    };

    regenUncovered(prevNearCovered_, nearCovered_);
    regenUncovered(prevNearWater_, nearWater_);

    prevNearCovered_.clear();
    prevNearWater_.clear();
}

void FarWorld::update(int pcx, int pcz,
                      float,
                      float fovDegrees, uint32_t screenHeight)
{
    const bool viewChanged =
        (std::abs(fovDegrees - lastFov_) > 0.01f) ||
        (screenHeight != lastScreenH_);

    if (viewChanged) {
        lastFov_ = fovDegrees;
        lastScreenH_ = screenHeight;
        updateLodLimits(fovDegrees, screenHeight);
    }

    if (viewChanged || pcx != lastPCX_ || pcz != lastPCZ_) {
        lastPCX_ = pcx;
        lastPCZ_ = pcz;
        nearCursor_ = 0;
    }

    applyCompleted();
    sweepDistant();
    dispatchJobs();
}

}
