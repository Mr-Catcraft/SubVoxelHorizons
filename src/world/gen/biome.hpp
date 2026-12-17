#pragma once

#include "world/gen/climate.hpp"

#include <cstdint>

namespace world::gen {

enum class Biome : uint8_t {
    DeepOcean = 0,
    Ocean,
    Beach,
    River,
    Swamp,
    Desert,
    Savanna,
    Plains,
    Hills,
    Mountains,
    SnowyPeaks,
    SnowyPlains,
    Tundra,
    COUNT
};

constexpr int BIOME_COUNT = static_cast<int>(Biome::COUNT);

const char* biomeName(Biome b);
Biome classifyBiome(const Climate& c);

}
