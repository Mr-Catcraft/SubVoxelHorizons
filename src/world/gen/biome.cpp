#include "world/gen/biome.hpp"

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
    if (c.riverNoise < -0.85f) return Biome::River;

    if (c.continentalness < -0.40f) return Biome::DeepOcean;
    if (c.continentalness < -0.15f) return Biome::Ocean;

    if (c.continentalness < -0.05f && c.erosion > 0.2f) return Biome::Beach;

    if (c.erosion < -0.4f) {
        if (c.temperature < -0.3f) return Biome::SnowyPeaks;
        if (c.peaksAndValleys > 0.2f) return Biome::Mountains;
        return Biome::Hills;
    }

    if (c.temperature < -0.3f) {
        if (c.humidity > 0.2f) return Biome::SnowyPlains;
        return Biome::Tundra;
    }

    if (c.temperature > 0.4f) {
        if (c.humidity < 0.1f) return Biome::Desert;
        if (c.humidity < 0.5f) return Biome::Savanna;
    }

    if (c.humidity > 0.6f && c.erosion > 0.3f) return Biome::Swamp;

    return Biome::Plains;
}

}
