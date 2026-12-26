#include "world/gen/biome.hpp"

#include <algorithm>

namespace world::gen {

const char* biomeName(Biome b) {
    switch (b) {
        case Biome::DeepOcean:   return "Deep Ocean";
        case Biome::Ocean:       return "Ocean";
        case Biome::Beach:       return "Beach";
        case Biome::River:       return "River";
        case Biome::Swamp:       return "Swamp";
        case Biome::Desert:      return "Desert";
        case Biome::Savanna:     return "Savanna";
        case Biome::Plains:      return "Plains";
        case Biome::Hills:       return "Hills";
        case Biome::Mountains:   return "Mountains";
        case Biome::SnowyPeaks:  return "Snowy Peaks";
        case Biome::SnowyPlains: return "Snowy Plains";
        case Biome::Tundra:      return "Tundra";
        default:                 return "Unknown";
    }
}

Biome classifyBiome(const Climate& c) {
    const float effHumidity = c.humidity - std::max(0.0f, c.continentalness) * 0.45f;

    if (c.riverNoise < -0.85f) return Biome::River;

    if (c.continentalness < -0.40f) return Biome::DeepOcean;
    if (c.continentalness < -0.15f) return Biome::Ocean;

    const bool cold   = c.temperature < -0.22f;
    const bool hot    = c.temperature >  0.28f;
    const bool alpine = c.erosion < -0.40f;

    if (alpine) {
        if (cold) return Biome::SnowyPeaks;
        if (c.peaksAndValleys > 0.15f) return Biome::Mountains;
        return Biome::Hills;
    }

    if (c.continentalness < -0.05f && c.erosion > 0.2f) {
        return cold ? Biome::SnowyPlains : Biome::Beach;
    }

    if (cold) {
        if (effHumidity > 0.05f) return Biome::SnowyPlains;
        return Biome::Tundra;
    }

    if (hot) {
        if (effHumidity < -0.10f) return Biome::Desert;
        if (effHumidity <  0.30f) return Biome::Savanna;
    }

    if (effHumidity > 0.45f && c.erosion > 0.25f) return Biome::Swamp;

    return Biome::Plains;
}

}
