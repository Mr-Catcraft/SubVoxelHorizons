#include "world/gen/biome_dump.hpp"

#include <cstdint>
#include <fstream>
#include <stdexcept>

namespace world::gen {

namespace {

struct RGB { uint8_t r, g, b; };

RGB biomeColor(Biome b) {
    switch (b) {
        case Biome::DeepOcean:   return { 15,  30,  80};
        case Biome::Ocean:       return { 30,  80, 160};
        case Biome::Beach:       return {230, 220, 160};
        case Biome::River:       return { 40, 100, 180};
        case Biome::Swamp:       return { 60,  95,  60};
        case Biome::Desert:      return {230, 200, 130};
        case Biome::Savanna:     return {180, 170,  80};
        case Biome::Plains:      return {110, 190,  90};
        case Biome::Hills:       return {140, 180, 100};
        case Biome::Mountains:   return {150, 150, 150};
        case Biome::SnowyPeaks:  return {245, 245, 245};
        case Biome::SnowyPlains: return {220, 230, 235};
        case Biome::Tundra:      return {180, 200, 190};
        default:                 return {255,   0, 255};
    }
}

}

void dumpBiomeMapPPM(const World& world, int x0, int z0, int width, int height,
                     const std::string& path) {
    if (width <= 0 || height <= 0) return;

    std::ofstream out(path, std::ios::binary);
    if (!out) throw std::runtime_error("Cannot open biome map file: " + path);

    out << "P6\n" << width << " " << height << "\n255\n";

    for (int z = 0; z < height; ++z) {
        for (int x = 0; x < width; ++x) {
            const Biome b = world.biomeAt(x0 + x, z0 + z);
            const RGB col = biomeColor(b);
            out.put(static_cast<char>(col.r));
            out.put(static_cast<char>(col.g));
            out.put(static_cast<char>(col.b));
        }
    }
}

}
