#pragma once

#include "world/gen/climate.hpp"
#include "world/gen/biome.hpp"
#include "world/gen/noise.hpp"
#include "world/voxel_format.hpp"

#include <cstdint>

namespace world::gen {

class TerrainGenerator {
public:
    explicit TerrainGenerator(uint64_t seed);

    int heightAt(float x, float z, const Climate& climate) const;

    void getSurfaceBlocks(const Climate& climate, Biome biome, BlockType& top, BlockType& filler) const;

private:
    NoiseLayer detailNoise_;
    NoiseLayer midNoise_;
};

}
