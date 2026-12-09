#include "world/gen/terrain_generator.hpp"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>

namespace world::gen {

TerrainGenerator::TerrainGenerator(uint64_t seed) {
    detailNoise_.configure(seed ^ 0xD00DULL, 0.08f, 3, 2.0f, 0.5f);
    midNoise_   .configure(seed ^ 0xBEEFULL, 0.025f, 3, 2.0f, 0.5f);
}

int TerrainGenerator::heightAt(float x, float z, const Climate& c) const {
    float baseHeight;
    if (c.continentalness < 0.0f) {
        baseHeight = WORLD_SEA_LEVEL + c.continentalness * 44.0f;
    } else {
        baseHeight = WORLD_SEA_LEVEL + c.continentalness * 76.0f;
    }

    const float erosionFactor = std::clamp((1.0f - c.erosion) * 0.5f, 0.0f, 1.0f);
    const float amplitude = 4.0f + erosionFactor * 76.0f;

    float height = baseHeight + c.peaksAndValleys * amplitude;

    if (c.continentalness > 0.0f) {
        height += midNoise_.sample(x, z) * 14.0f * erosionFactor;
        height += detailNoise_.sample(x, z) * 3.0f * erosionFactor;
    }

    const float river = c.riverNoise;
    const float riverWidth = 0.08f;

    if (std::abs(river) < riverWidth) {
        const float depthFactor = 1.0f - (std::abs(river) / riverWidth);
        const float riverbedHeight = static_cast<float>(WORLD_SEA_LEVEL) - 2.0f;

        if (height > riverbedHeight) {
            height = glm::mix(height, riverbedHeight, depthFactor);
        }
    }

    const int yi = static_cast<int>(std::floor(height));
    return std::clamp(yi, 1, WORLD_MAX_Y - 4);
}

void TerrainGenerator::getSurfaceBlocks(const Climate& c, Biome biome, BlockType& top, BlockType& filler) const {
    top = BlockType::Grass;
    filler = BlockType::Dirt;

    switch (biome) {
        case Biome::Desert:
        case Biome::Beach:
        case Biome::Ocean:
        case Biome::DeepOcean:
        case Biome::River:
            top = BlockType::Sand;
            filler = BlockType::Sand;
            break;
        case Biome::SnowyPeaks:
        case Biome::SnowyPlains:
        case Biome::Tundra:
            top = BlockType::Snow;
            filler = BlockType::Dirt;
            break;
        case Biome::Mountains:
            top = BlockType::Stone;
            filler = BlockType::Stone;
            break;
        default:
            break;
    }
}

}
