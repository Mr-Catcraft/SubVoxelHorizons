#pragma once

#include "world/gen/noise.hpp"

#include <cstdint>

namespace world::gen {

struct Climate {
    float continentalness;
    float erosion;
    float peaksAndValleys;
    float weirdness;
    float temperature;
    float humidity;
    float riverNoise;
};

class ClimateSampler {
public:
    explicit ClimateSampler(uint64_t seed);

    Climate sample(float x, float z) const;

private:
    NoiseLayer continental_;
    NoiseLayer erosion_;
    NoiseLayer peaksValleys_;
    NoiseLayer weirdness_;
    NoiseLayer temperature_;
    NoiseLayer humidity_;
    NoiseLayer river_;
    DomainWarp contWarp_;
};

}
