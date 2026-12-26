#pragma once

#include "world/gen/climate.hpp"
#include "world/gen/biome.hpp"
#include "world/gen/noise.hpp"
#include "block/voxel_format.hpp"

#include <cstdint>

namespace world::gen {

class TerrainGenerator {
public:
    explicit TerrainGenerator(uint64_t seed);

    int heightAt(float x, float z, const Climate& climate) const;

    void getSurfaceBlocks(Biome biome, BlockType& top, BlockType& filler, int height = -1) const;

    bool isCave(int wx, int wy, int wz, int surfaceY) const;

private:
    NoiseLayer detailNoise_;
    NoiseLayer midNoise_;
    NoiseLayer ridgeNoise_;
    NoiseLayer ridgeDetail_;
    NoiseLayer mountainMask_;
    NoiseLayer styleNoise_;
    NoiseLayer caveA_;
    NoiseLayer caveB_;
    NoiseLayer caveCheese_;
    NoiseLayer caveMask_;
};

}
