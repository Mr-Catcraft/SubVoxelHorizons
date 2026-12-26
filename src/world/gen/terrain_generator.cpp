#include "world/gen/terrain_generator.hpp"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>

namespace world::gen {

namespace {

float smoothstep(float e0, float e1, float x) {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float terrace(float h, float step, float strength) {
    if (strength <= 0.0f) return h;
    const float t = h / step;
    const float f = std::floor(t);
    const float rem = t - f;
    const float smoothRem = smoothstep(0.35f, 0.65f, rem);
    const float terraced = (f + smoothRem) * step;
    return glm::mix(h, terraced, strength);
}

}

TerrainGenerator::TerrainGenerator(uint64_t seed) {
    detailNoise_  .configure      (seed ^ 0xD00DULL,       0.08f,  3, 2.0f, 0.5f);
    midNoise_     .configure      (seed ^ 0xBEEFULL,       0.025f, 3, 2.0f, 0.5f);
    ridgeNoise_   .configureRidged(seed ^ 0xDEADBEEF01ULL, 0.0045f, 5, 2.1f, 0.55f);
    ridgeDetail_  .configureRidged(seed ^ 0xDEADBEEF02ULL, 0.018f,  3, 2.0f, 0.5f);
    mountainMask_ .configure      (seed ^ 0xDEADBEEF03ULL, 0.0025f, 3, 2.0f, 0.5f);
    styleNoise_   .configure      (seed ^ 0xDEADBEEF04ULL, 0.0011f, 2, 2.0f, 0.5f);
    caveA_        .configure      (seed ^ 0xCA7E01ULL,    0.012f,  2, 2.0f, 0.5f);
    caveB_        .configure      (seed ^ 0xCA7E02ULL,    0.012f,  2, 2.0f, 0.5f);
    caveCheese_   .configure      (seed ^ 0xCA7E03ULL,    0.006f,  2, 2.0f, 0.5f);
    caveMask_     .configure      (seed ^ 0xCA7E04ULL,    0.0035f, 2, 2.0f, 0.5f);
}

int TerrainGenerator::heightAt(float x, float z, const Climate& c) const {
    float baseHeight;
    if (c.continentalness < 0.0f) {
        baseHeight = WORLD_SEA_LEVEL + c.continentalness * 44.0f;
    } else {
        baseHeight = WORLD_SEA_LEVEL + c.continentalness * 76.0f;
    }

    const float erosionFactor  = std::clamp((1.0f - c.erosion) * 0.5f, 0.0f, 1.0f);
    const float inland         = smoothstep(0.10f, 0.55f, c.continentalness);
    const float unEroded       = smoothstep(0.55f, 0.75f, erosionFactor);
    const float maskNoise      = 0.5f + 0.5f * mountainMask_.sample(x, z);
    const float rangeStrength  = 0.7f + 0.3f * maskNoise;
    const float peakSignal     = 0.6f + 0.4f * smoothstep(-0.2f, 0.4f, c.peaksAndValleys);
    const float mountainFactor = inland * unEroded * rangeStrength * peakSignal;
    const float undulationAmp  = 4.0f + erosionFactor * 18.0f;

    float height = baseHeight + c.peaksAndValleys * undulationAmp;

    if (c.continentalness > 0.0f) {
        height += midNoise_.sample(x, z) * 14.0f * erosionFactor;
        height += detailNoise_.sample(x, z) * 3.0f * erosionFactor;
    } else {
        const float shelf = smoothstep(0.0f, -0.25f, c.continentalness);
        height += midNoise_.sample(x * 0.7f, z * 0.7f) * 5.0f * shelf;
        const float deep = smoothstep(-0.45f, -0.85f, c.continentalness);
        if (deep > 0.001f) {
            const float trench = std::max(0.0f, ridgeNoise_.sample(x * 1.7f, z * 1.7f));
            height -= deep * (10.0f + trench * 30.0f);
        }
    }

    if (mountainFactor > 0.001f) {
        const float style = styleNoise_.sample(x, z);
        const float styleT = 0.5f + 0.5f * style;
        const float ridge = ridgeNoise_.sample(x, z);
        const float ridgeDetail = ridgeDetail_.sample(x, z);
        const float exponent = 1.25f + 0.35f * styleT;
        const float r1 = std::pow(std::max(0.0f, ridge), exponent);
        const float r2 = std::max(0.0f, ridgeDetail) * 0.20f;
        const float reliefCap = 1.05f + 0.15f * styleT;
        const float reliefAmp = 58.0f + 14.0f * styleT;
        const float relief = std::min(r1 + r2, reliefCap) * reliefAmp;
        height += relief * mountainFactor;
    }

    const float effHumidity = c.humidity - std::max(0.0f, c.continentalness) * 0.45f;

    const float hot = smoothstep(0.3f, 0.6f, c.temperature);
    const float dry = 1.0f - smoothstep(-0.15f, 0.25f, effHumidity);
    const float duneMask = hot * dry * (1.0f - mountainFactor) * smoothstep(0.0f, 0.12f, c.continentalness);
    if (duneMask > 0.001f) {
        const float d = detailNoise_.sample(x * 0.35f + 31.0f, z * 0.35f - 17.0f);
        height += (std::abs(d) * 9.0f - 1.5f) * duneMask;
    }

    const float swamp = smoothstep(0.35f, 0.6f, effHumidity)
        * smoothstep(0.2f, 0.45f, c.erosion)
        * smoothstep(-0.15f, 0.0f, c.continentalness)
        * (1.0f - smoothstep(0.15f, 0.4f, c.continentalness))
        * smoothstep(-0.2f, 0.1f, c.temperature);
    if (swamp > 0.001f) {
        const float target = static_cast<float>(WORLD_SEA_LEVEL) - 1.0f + detailNoise_.sample(x * 0.3f, z * 0.3f) * 1.5f;
        height = glm::mix(height, target, swamp * 0.85f);
    }

    if (c.continentalness > -0.16f && c.continentalness < 0.06f &&
        height > static_cast<float>(WORLD_SEA_LEVEL) - 5.0f) {
        const float coast = smoothstep(-0.16f, -0.06f, c.continentalness)
            * (1.0f - smoothstep(0.0f, 0.06f, c.continentalness));
        if (coast > 0.001f) {
            const float target = static_cast<float>(WORLD_SEA_LEVEL) + 1.0f + detailNoise_.sample(x * 0.5f, z * 0.5f) * 0.9f;
            const float falloff = 1.0f - smoothstep(3.0f, 6.0f, std::abs(height - target));
            height = glm::mix(height, target, coast * falloff * 0.8f);
        }
    }

    const float river = c.riverNoise;
    const float riverWidth = 0.07f + 0.03f * (0.5f + 0.5f * midNoise_.sample(x * 0.5f + 17.0f, z * 0.5f - 9.0f));
    if (std::abs(river) < riverWidth) {
        const float depthFactor = 1.0f - (std::abs(river) / riverWidth);
        const float riverbedHeight = static_cast<float>(WORLD_SEA_LEVEL) - 2.0f - detailNoise_.sample(x, z) * 1.5f;
        const float cutStrength = depthFactor * depthFactor * (3.0f - 2.0f * depthFactor) * (1.0f - mountainFactor * 0.75f);
        if (height > riverbedHeight && cutStrength > 0.001f) {
            height = glm::mix(height, riverbedHeight, cutStrength);
        }
    }

    const float terraceStrength = mountainFactor * 0.22f;
    if (terraceStrength > 0.001f) height = terrace(height, 8.0f, terraceStrength);

    const int yi = static_cast<int>(std::floor(height));
    return std::clamp(yi, 1, WORLD_MAX_Y - 4);
}

void TerrainGenerator::getSurfaceBlocks(Biome biome, BlockType& top, BlockType& filler, int height) const {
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

    if (height >= 0) {
        const bool hotBiome = (biome == Biome::Desert || biome == Biome::Beach ||
                               biome == Biome::Ocean  || biome == Biome::DeepOcean ||
                               biome == Biome::River  || biome == Biome::Savanna);
        const bool coldBiome = (biome == Biome::SnowyPeaks || biome == Biome::SnowyPlains ||
                                biome == Biome::Tundra);
        if (hotBiome) {
            if (height > 210) {
                top = BlockType::Stone;
                filler = BlockType::Stone;
            }
        } else {
            const int snowLine = coldBiome ? 150 : 180;
            const int rockLine = coldBiome ? 200 : 225;
            if (height > rockLine) {
                top = BlockType::Stone;
                filler = BlockType::Stone;
            } else if (height > snowLine) {
                top = BlockType::Snow;
                filler = BlockType::Stone;
            }
        }
    }
}

bool TerrainGenerator::isCave(int wx, int wy, int wz, int surfaceY) const {
    if (wy < 6) return false;

    const int crust = (surfaceY <= WORLD_SEA_LEVEL + 2) ? 10 : 5;
    if (wy > surfaceY - crust) return false;

    const float fx = static_cast<float>(wx);
    const float fy = static_cast<float>(wy);
    const float fz = static_cast<float>(wz);

    if (caveMask_.sample(fx, fz) < 0.10f) return false;

    const float a = caveA_.sample3D(fx, fy, fz);
    const float b = caveB_.sample3D(fx, fy, fz);
    if (std::abs(a) < 0.055f && std::abs(b) < 0.055f) return true;

    const float cheeseThreshold = wy < 28 ? 0.50f : 0.62f;
    return caveCheese_.sample3D(fx, fy, fz) > cheeseThreshold;
}

}
