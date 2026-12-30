#pragma once

#include "block/voxel_format.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

namespace world {

constexpr int MAX_LIGHT = 15;
constexpr int LIGHT_CHANNELS = 4;
constexpr int LIGHT_SKY_CHANNEL = 3;
constexpr int LIGHT_DIM = CHUNK_SIZE_X * 3;
constexpr int LIGHT_AREA = LIGHT_DIM * LIGHT_DIM;
constexpr int LIGHT_VOLUME = LIGHT_AREA * LIGHT_DIM;
constexpr int LIGHT_NEIGHBORS = 27;
constexpr int LIGHT_CENTER = 13;

using SkyCover = std::array<uint8_t, CHUNK_SIZE_X * CHUNK_SIZE_Z>;

struct BlockLightProps {
    std::array<uint8_t, LIGHT_CHANNELS> cost{};
    std::array<uint8_t, 3> emission{};
    uint8_t skyFall = MAX_LIGHT;

    bool operator==(const BlockLightProps& o) const {
        return cost == o.cost && emission == o.emission && skyFall == o.skyFall;
    }
};

inline BlockLightProps lightProps(uint8_t voxel) {
    BlockLightProps p{};

    switch (unpackBlockType(voxel)) {
        case BlockType::Air:
            p.cost = {1, 1, 1, 1};
            p.skyFall = 0;
            break;

        case BlockType::Water:
            p.cost = {3, 2, 1, 2};
            p.skyFall = 2;
            break;

        case BlockType::Glowstone:
            p.emission = {15, 12, 7};
            break;

        default:
            break;
    }

    const bool emissiveFlag = (unpackVoxelFlags(voxel) & 0x01u) != 0u;

    if (emissiveFlag && p.emission[0] == 0 && p.emission[1] == 0 && p.emission[2] == 0) {
        p.emission = {12, 12, 12};
    }

    return p;
}

inline const std::array<BlockLightProps, 256>& lightTable() {
    static const std::array<BlockLightProps, 256> table = []() {
        std::array<BlockLightProps, 256> t{};
        for (int i = 0; i < 256; ++i) {
            t[i] = lightProps(static_cast<uint8_t>(i));
        }
        return t;
    }();

    return table;
}

inline const std::array<std::array<float, 3>, 8>& albedoTable() {
    static const std::array<std::array<float, 3>, 8> table = {{
        {0.00f, 0.00f, 0.00f},
        {0.28f, 0.78f, 0.32f},
        {0.55f, 0.36f, 0.20f},
        {0.52f, 0.54f, 0.58f},
        {1.00f, 0.86f, 0.42f},
        {0.86f, 0.80f, 0.55f},
        {0.20f, 0.40f, 0.75f},
        {0.95f, 0.95f, 0.98f}
    }};

    return table;
}

inline SkyCover computeSkyCover(const std::array<uint8_t, CHUNK_VOLUME>& voxels) {
    const auto& table = lightTable();
    SkyCover cover{};

    for (int i = 0; i < CHUNK_SIZE_X * CHUNK_SIZE_Z; ++i) {
        int sum = 0;

        for (int y = 0; y < CHUNK_SIZE_Y && sum < MAX_LIGHT; ++y) {
            sum += table[voxels[i + CHUNK_SIZE_X * CHUNK_SIZE_Z * y]].skyFall;
        }

        cover[i] = static_cast<uint8_t>(std::min(sum, MAX_LIGHT));
    }

    return cover;
}

struct LightSnapshot {
    std::array<std::array<uint8_t, CHUNK_VOLUME>, LIGHT_NEIGHBORS> voxels{};
    std::array<bool, LIGHT_NEIGHBORS> present{};
    std::array<bool, 9> columnPresent{};
    std::array<uint8_t, LIGHT_AREA> skyEntry{};
    int chunkY = 0;
};

struct LightResult {
    std::shared_ptr<const ChunkLightData> data;
    uint16_t uniform = LIGHT_FULL_SKY;
};

class LightSolver {
public:
    LightSolver() : voxels_(LIGHT_VOLUME) {
        for (auto& level : levels_) {
            level.resize(LIGHT_VOLUME);
        }
    }

    LightResult solve(const LightSnapshot& snapshot) {
        loadVoxels(snapshot);
        solveSky(snapshot);
        solveBlockLight();
        solveBounce();
        return extractCenter();
    }

    uint16_t sample(int x, int y, int z) const {
        const int i = (x + CHUNK_SIZE_X)
                    + LIGHT_DIM * ((z + CHUNK_SIZE_Z)
                    + LIGHT_DIM * (y + CHUNK_SIZE_Y));

        return packLight(
            levels_[0][i],
            levels_[1][i],
            levels_[2][i],
            levels_[3][i]
        );
    }

private:
    std::vector<uint8_t> voxels_;
    std::array<std::vector<uint8_t>, LIGHT_CHANNELS> levels_;
    std::array<std::vector<uint32_t>, MAX_LIGHT + 1> buckets_;
    std::vector<uint32_t> emitters_;

    void loadVoxels(const LightSnapshot& snapshot) {
        const auto& table = lightTable();
        emitters_.clear();

        for (int k = 0; k < LIGHT_NEIGHBORS; ++k) {
            const int nx = k % 3;
            const int nz = (k / 3) % 3;
            const int ny = k / 9;

            const bool air = snapshot.columnPresent[nx + 3 * nz]
                          && snapshot.chunkY + ny - 1 >= 0;

            const uint8_t fill = packVoxel(air ? BlockType::Air : BlockType::Stone);

            for (int y = 0; y < CHUNK_SIZE_Y; ++y) {
                for (int z = 0; z < CHUNK_SIZE_Z; ++z) {
                    const int dst = nx * CHUNK_SIZE_X
                                  + LIGHT_DIM * ((nz * CHUNK_SIZE_Z + z)
                                  + LIGHT_DIM * (ny * CHUNK_SIZE_Y + y));

                    if (!snapshot.present[k]) {
                        std::memset(&voxels_[dst], fill, CHUNK_SIZE_X);
                        continue;
                    }

                    const uint8_t* src = &snapshot.voxels[k][CHUNK_SIZE_X * (z + CHUNK_SIZE_Z * y)];
                    std::memcpy(&voxels_[dst], src, CHUNK_SIZE_X);

                    for (int x = 0; x < CHUNK_SIZE_X; ++x) {
                        const auto& e = table[src[x]].emission;

                        if (e[0] | e[1] | e[2]) {
                            emitters_.push_back(static_cast<uint32_t>(dst + x));
                        }
                    }
                }
            }
        }
    }

    void solveSky(const LightSnapshot& snapshot) {
        const auto& table = lightTable();
        auto& level = levels_[LIGHT_SKY_CHANNEL];

        for (int column = 0; column < LIGHT_AREA; ++column) {
            int value = snapshot.skyEntry[column];

            for (int y = LIGHT_DIM - 1; y >= 0; --y) {
                const int i = column + LIGHT_AREA * y;
                value = std::max(0, value - static_cast<int>(table[voxels_[i]].skyFall));
                level[i] = static_cast<uint8_t>(value);
            }
        }

        for (int y = 0; y < LIGHT_DIM; ++y) {
            for (int z = 0; z < LIGHT_DIM; ++z) {
                for (int x = 0; x < LIGHT_DIM; ++x) {
                    const int i = x + LIGHT_DIM * (z + LIGHT_DIM * y);
                    const int value = level[i];

                    if (value <= 1) {
                        continue;
                    }

                    auto darker = [&](int n) {
                        const int cost = table[voxels_[n]].cost[LIGHT_SKY_CHANNEL];
                        return cost != 0 && value - cost > level[n];
                    };

                    if ((x > 0 && darker(i - 1))
                     || (x < LIGHT_DIM - 1 && darker(i + 1))
                     || (z > 0 && darker(i - LIGHT_DIM))
                     || (z < LIGHT_DIM - 1 && darker(i + LIGHT_DIM))
                     || (y > 0 && darker(i - LIGHT_AREA))
                     || (y < LIGHT_DIM - 1 && darker(i + LIGHT_AREA))) {
                        buckets_[value].push_back(static_cast<uint32_t>(i));
                    }
                }
            }
        }

        propagate(LIGHT_SKY_CHANNEL);
    }

    void solveBlockLight() {
        const auto& table = lightTable();

        for (int c = 0; c < 3; ++c) {
            std::fill(levels_[c].begin(), levels_[c].end(), uint8_t{0});

            for (const uint32_t i : emitters_) {
                const uint8_t value = table[voxels_[i]].emission[c];

                if (value == 0) {
                    continue;
                }

                levels_[c][i] = value;
                buckets_[value].push_back(i);
            }

            propagate(c);
        }
    }

    void solveBounce() {
        const auto& albedo = albedoTable();

        for (int c = 0; c < 3; ++c) {
            auto& level = levels_[c];
            const auto& sky = levels_[LIGHT_SKY_CHANNEL];

            for (int y = 0; y < LIGHT_DIM; ++y) {
                for (int z = 0; z < LIGHT_DIM; ++z) {
                    for (int x = 0; x < LIGHT_DIM; ++x) {
                        const int i = x + LIGHT_DIM * (z + LIGHT_DIM * y);
                        const BlockType bt = unpackBlockType(voxels_[i]);

                        if (bt == BlockType::Air || bt == BlockType::Water
                            || bt == BlockType::Glowstone) {
                            continue;
                        }

                        int blockSum = 0;
                        int skySum = 0;
                        int count = 0;

                        auto tryAdd = [&](int n) {
                            if (unpackBlockType(voxels_[n]) == BlockType::Air) {
                                blockSum += level[n];
                                skySum += sky[n];
                                ++count;
                            }
                        };

                        if (x > 0)              tryAdd(i - 1);
                        if (x < LIGHT_DIM - 1)  tryAdd(i + 1);
                        if (z > 0)              tryAdd(i - LIGHT_DIM);
                        if (z < LIGHT_DIM - 1)  tryAdd(i + LIGHT_DIM);
                        if (y > 0)              tryAdd(i - LIGHT_AREA);
                        if (y < LIGHT_DIM - 1)  tryAdd(i + LIGHT_AREA);

                        if (count == 0) {
                            continue;
                        }

                        const float alb = albedo[static_cast<size_t>(bt)][c];

                        if (alb <= 0.0f) {
                            continue;
                        }

                        const float invCount = 1.0f / static_cast<float>(count);
                        const float blockBounce = static_cast<float>(blockSum) * invCount * alb * 0.5f;
                        const float skyBounce = static_cast<float>(skySum) * invCount * alb * 0.3f;
                        const int value = std::min(MAX_LIGHT, static_cast<int>(blockBounce + skyBounce));

                        if (value > level[i]) {
                            level[i] = static_cast<uint8_t>(value);

                            if (value > 1) {
                                buckets_[value].push_back(static_cast<uint32_t>(i));
                            }
                        }
                    }
                }
            }

            propagate(c);
        }
    }

    void propagate(int channel) {
        const auto& table = lightTable();
        auto& level = levels_[channel];

        for (int current = MAX_LIGHT; current > 1; --current) {
            for (const uint32_t index : buckets_[current]) {
                const int i = static_cast<int>(index);

                if (level[i] != current) {
                    continue;
                }

                const int x = i % LIGHT_DIM;
                const int z = (i / LIGHT_DIM) % LIGHT_DIM;
                const int y = i / LIGHT_AREA;

                auto relax = [&](int n) {
                    const int cost = table[voxels_[n]].cost[channel];

                    if (cost == 0) {
                        return;
                    }

                    const int next = current - cost;

                    if (next <= level[n]) {
                        return;
                    }

                    level[n] = static_cast<uint8_t>(next);

                    if (next > 1) {
                        buckets_[next].push_back(static_cast<uint32_t>(n));
                    }
                };

                if (x > 0)              relax(i - 1);
                if (x < LIGHT_DIM - 1)  relax(i + 1);
                if (z > 0)              relax(i - LIGHT_DIM);
                if (z < LIGHT_DIM - 1)  relax(i + LIGHT_DIM);
                if (y > 0)              relax(i - LIGHT_AREA);
                if (y < LIGHT_DIM - 1)  relax(i + LIGHT_AREA);
            }

            buckets_[current].clear();
        }

        buckets_[1].clear();
    }

    LightResult extractCenter() const {
        auto data = std::make_shared<ChunkLightData>();
        const uint16_t first = sample(0, 0, 0);
        bool uniform = true;

        for (int y = 0; y < CHUNK_SIZE_Y; ++y) {
            for (int z = 0; z < CHUNK_SIZE_Z; ++z) {
                for (int x = 0; x < CHUNK_SIZE_X; ++x) {
                    const uint16_t value = sample(x, y, z);
                    (*data)[x + CHUNK_SIZE_X * (z + CHUNK_SIZE_Z * y)] = value;
                    uniform = uniform && value == first;
                }
            }
        }

        LightResult result;
        result.uniform = first;

        if (!uniform) {
            result.data = std::move(data);
        }

        return result;
    }
};

}
